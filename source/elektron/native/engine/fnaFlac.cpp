#include "fnaFlac.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace fna::flac
{
    namespace
    {
        constexpr uint32_t blockSize = 4096;
        constexpr int maxRiceParam = 14;

        std::array<uint8_t, 256> makeCrc8()
        {
            std::array<uint8_t, 256> t{};
            for(uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for(int k = 0; k < 8; ++k) c = (c & 0x80u) ? ((c << 1) ^ 0x07u) : (c << 1); t[i] = uint8_t(c); }
            return t;
        }
        std::array<uint16_t, 256> makeCrc16()
        {
            std::array<uint16_t, 256> t{};
            for(uint32_t i = 0; i < 256; ++i) { uint32_t c = i << 8; for(int k = 0; k < 8; ++k) c = (c & 0x8000u) ? ((c << 1) ^ 0x8005u) : (c << 1); t[i] = uint16_t(c); }
            return t;
        }
        const std::array<uint8_t, 256> crc8Table = makeCrc8();
        const std::array<uint16_t, 256> crc16Table = makeCrc16();
        uint8_t crc8(const uint8_t* p, size_t n) { uint8_t c = 0; while(n--) c = crc8Table[c ^ *p++]; return c; }
        uint16_t crc16(const uint8_t* p, size_t n) { uint16_t c = 0; while(n--) c = uint16_t((c << 8) ^ crc16Table[(c >> 8) ^ *p++]); return c; }

        class BitWriter
        {
        public:
            explicit BitWriter(std::vector<uint8_t>& out) : m_out(out) {}
            void put(uint64_t value, int bits)
            {
                for(int i = bits - 1; i >= 0; --i)
                {
                    m_acc = (m_acc << 1) | ((value >> i) & 1u);
                    if(++m_n == 8) { m_out.push_back(uint8_t(m_acc)); m_acc = 0; m_n = 0; }
                }
            }
            void unary(uint32_t zeros)
            {
                while(zeros >= 8 && m_n == 0) { m_out.push_back(0); zeros -= 8; }
                while(zeros--) put(0, 1);
                put(1, 1);
            }
            void align() { while(m_n) put(0, 1); }
        private:
            std::vector<uint8_t>& m_out;
            uint32_t m_acc = 0; int m_n = 0;
        };

        class BitReader
        {
        public:
            BitReader(const uint8_t* p, size_t n) : m_p(p), m_n(n) {}
            bool get(int bits, uint64_t& v)
            {
                v = 0;
                if(m_pos + size_t(bits) > m_n * 8) return false;
                for(int i = 0; i < bits; ++i) { v = (v << 1) | ((m_p[m_pos >> 3] >> (7 - (m_pos & 7))) & 1u); ++m_pos; }
                return true;
            }
            bool unary(uint32_t& zeros)
            {
                zeros = 0;
                for(;;)
                {
                    if(m_pos >= m_n * 8) return false;
                    const bool bit = (m_p[m_pos >> 3] >> (7 - (m_pos & 7))) & 1u;
                    ++m_pos;
                    if(bit) return true;
                    if(++zeros > (1u << 24)) return false;
                }
            }
            void align() { m_pos = (m_pos + 7) & ~size_t(7); }
            [[nodiscard]] size_t bytePos() const { return m_pos >> 3; }
        private:
            const uint8_t* m_p; size_t m_n; size_t m_pos = 0;
        };

        uint32_t fold(const int32_t r) { return r >= 0 ? uint32_t(r) << 1 : (uint32_t(-(int64_t(r))) << 1) - 1u; }
        int32_t unfold(const uint32_t u) { return (u & 1u) ? -int32_t((u + 1u) >> 1) : int32_t(u >> 1); }

        void residualFixed(const int16_t* x, const uint32_t n, const int order, std::vector<int32_t>& r)
        {
            r.resize(n - uint32_t(order));
            for(uint32_t i = uint32_t(order); i < n; ++i)
            {
                int32_t v;
                switch(order)
                {
                    case 0: v = x[i]; break;
                    case 1: v = int32_t(x[i]) - x[i - 1]; break;
                    case 2: v = int32_t(x[i]) - 2 * int32_t(x[i - 1]) + x[i - 2]; break;
                    case 3: v = int32_t(x[i]) - 3 * int32_t(x[i - 1]) + 3 * int32_t(x[i - 2]) - x[i - 3]; break;
                    default: v = int32_t(x[i]) - 4 * int32_t(x[i - 1]) + 6 * int32_t(x[i - 2]) - 4 * int32_t(x[i - 3]) + x[i - 4]; break;
                }
                r[i - uint32_t(order)] = v;
            }
        }

        // Approximate Rice cost (bits) of a partition with folded sum `s` over `count` samples at parameter k, and the best k.
        uint64_t riceCost(const uint64_t s, const uint32_t count, int& bestK)
        {
            uint64_t best = ~uint64_t(0);
            bestK = 0;
            for(int k = 0; k <= maxRiceParam; ++k)
            {
                const uint64_t bits = uint64_t(count) * uint64_t(k + 1) + (s >> k);
                if(bits < best) { best = bits; bestK = k; }
            }
            return best;
        }

        struct Plan { uint64_t bits = ~uint64_t(0); int order = -1, partOrder = 0; std::vector<int> params; };

        void writeUtf8(std::vector<uint8_t>& out, uint64_t v)
        {
            if(v < 0x80) { out.push_back(uint8_t(v)); return; }
            int extra = 1;
            while(extra < 6 && v >= (uint64_t(1) << (5 * extra + 6))) ++extra;
            out.push_back(uint8_t((0xFF00u >> (extra + 1)) & 0xFFu) | uint8_t(v >> (6 * extra)));
            for(int i = extra - 1; i >= 0; --i) out.push_back(uint8_t(0x80u | ((v >> (6 * i)) & 0x3Fu)));
        }

        bool readUtf8(const uint8_t* p, size_t n, size_t& used, uint64_t& v)
        {
            if(n == 0) return false;
            const uint8_t b = p[0];
            if(b < 0x80) { used = 1; v = b; return true; }
            int extra = 0;
            while(extra < 7 && (b & (0x80u >> (extra + 1)))) ++extra;
            if(extra < 1 || extra > 6 || size_t(extra) >= n) return false;
            v = b & (0x3Fu >> extra);
            for(int i = 1; i <= extra; ++i) { if((p[i] & 0xC0u) != 0x80u) return false; v = (v << 6) | (p[i] & 0x3Fu); }
            used = size_t(extra) + 1;
            return true;
        }
    }

    bool encode(const int16_t* pcm, const uint64_t frames, const uint32_t rate, std::vector<uint8_t>& out)
    {
        if(!pcm || frames == 0 || rate < 1 || rate > 655350 || frames >= (uint64_t(1) << 36)) return false;
        const size_t start = out.size();
        // ---- "fLaC" + STREAMINFO (last metadata block) ----
        const uint8_t magic[4] = {'f', 'L', 'a', 'C'};
        out.insert(out.end(), magic, magic + 4);
        out.push_back(0x80); out.push_back(0); out.push_back(0); out.push_back(34);
        const size_t infoAt = out.size();
        {
            BitWriter w(out);
            w.put(blockSize, 16); w.put(blockSize, 16);
            w.put(0, 24); w.put(0, 24);                 // frame sizes unknown
            w.put(rate, 20); w.put(0, 3); w.put(15, 5); // 1 channel, 16 bits
            w.put(frames, 36);
            w.put(0, 32); w.put(0, 32); w.put(0, 32); w.put(0, 32);   // MD5 unset
            w.align();
        }
        (void)infoAt;
        std::vector<int32_t> r;
        std::vector<uint64_t> sums;
        std::vector<uint8_t> frame;
        for(uint64_t at = 0, number = 0; at < frames; at += blockSize, ++number)
        {
            const uint32_t n = uint32_t(std::min<uint64_t>(blockSize, frames - at));
            const int16_t* x = pcm + at;
            frame.clear();
            // frame header
            frame.push_back(0xFF); frame.push_back(0xF8);
            const uint32_t sizeCode = n == blockSize ? 12u : (n - 1 <= 255 ? 6u : 7u);
            frame.push_back(uint8_t((sizeCode << 4) | 0u));
            frame.push_back(0);   // mono, size from STREAMINFO
            writeUtf8(frame, number);
            if(sizeCode == 6) frame.push_back(uint8_t(n - 1));
            else if(sizeCode == 7) { frame.push_back(uint8_t((n - 1) >> 8)); frame.push_back(uint8_t((n - 1) & 0xFF)); }
            frame.push_back(crc8(frame.data(), frame.size()));
            // subframe
            bool constant = true;
            for(uint32_t i = 1; i < n; ++i) if(x[i] != x[0]) { constant = false; break; }
            BitWriter w(frame);
            if(constant)
            {
                w.put(0, 1); w.put(0, 6); w.put(0, 1); w.put(uint16_t(x[0]), 16);
            }
            else
            {
                Plan best;
                for(int order = 0; order <= 4; ++order)
                {
                    if(n <= uint32_t(order) + 1) break;
                    residualFixed(x, n, order, r);
                    int pmax = 0;
                    while(pmax < 6 && (n % (1u << (pmax + 1))) == 0 && (n >> (pmax + 1)) > uint32_t(order)) ++pmax;
                    const uint32_t parts = 1u << pmax;
                    sums.assign(parts, 0);
                    {
                        const uint32_t per = n >> pmax;
                        for(uint32_t p = 0, idx = 0; p < parts; ++p)
                        {
                            const uint32_t count = p == 0 ? per - uint32_t(order) : per;
                            uint64_t s = 0;
                            for(uint32_t k = 0; k < count; ++k) s += fold(r[idx++]);
                            sums[p] = s;
                        }
                    }
                    for(int po = pmax; po >= 0; --po)
                    {
                        const uint32_t pp = 1u << po, per = n >> po;
                        uint64_t bits = 8 + 16 * uint64_t(order) + 6 + 4 + 4 * uint64_t(pp) + 0;
                        std::vector<int> params(pp);
                        for(uint32_t p = 0; p < pp; ++p)
                        {
                            int k;
                            const uint32_t count = p == 0 ? per - uint32_t(order) : per;
                            bits += riceCost(sums[p], count, k);
                            params[p] = k;
                        }
                        if(bits < best.bits) { best.bits = bits; best.order = order; best.partOrder = po; best.params = std::move(params); }
                        if(po > 0)
                        {
                            const uint32_t half = pp / 2;
                            for(uint32_t p = 0; p < half; ++p) sums[p] = sums[2 * p] + sums[2 * p + 1];
                            sums.resize(half);
                        }
                    }
                }
                const uint64_t verbatimBits = 8 + 16 * uint64_t(n);
                if(best.order < 0 || best.bits >= verbatimBits)
                {
                    w.put(0, 1); w.put(1, 6); w.put(0, 1);
                    for(uint32_t i = 0; i < n; ++i) w.put(uint16_t(x[i]), 16);
                }
                else
                {
                    w.put(0, 1); w.put(8 + uint32_t(best.order), 6); w.put(0, 1);
                    for(int i = 0; i < best.order; ++i) w.put(uint16_t(x[i]), 16);
                    residualFixed(x, n, best.order, r);
                    w.put(0, 2); w.put(uint32_t(best.partOrder), 4);
                    const uint32_t pp = 1u << best.partOrder, per = n >> best.partOrder;
                    uint32_t idx = 0;
                    for(uint32_t p = 0; p < pp; ++p)
                    {
                        const int k = best.params[p];
                        w.put(uint32_t(k), 4);
                        const uint32_t count = p == 0 ? per - uint32_t(best.order) : per;
                        for(uint32_t j = 0; j < count; ++j)
                        {
                            const uint32_t u = fold(r[idx++]);
                            w.unary(u >> k);
                            if(k) w.put(u & ((1u << k) - 1u), k);
                        }
                    }
                }
            }
            w.align();
            const uint16_t c = crc16(frame.data(), frame.size());
            frame.push_back(uint8_t(c >> 8)); frame.push_back(uint8_t(c & 0xFF));
            out.insert(out.end(), frame.begin(), frame.end());
        }
        return out.size() > start;
    }

    bool info(const uint8_t* data, const size_t size, uint32_t& rate, uint64_t& frames)
    {
        if(!data || size < 4 + 4 + 34 || std::memcmp(data, "fLaC", 4) != 0 || (data[4] & 0x7Fu) != 0) return false;
        BitReader r(data + 8, 34);
        uint64_t minB, maxB, a, b, sr, ch, bps, ts;
        if(!r.get(16, minB) || !r.get(16, maxB) || !r.get(24, a) || !r.get(24, b) || !r.get(20, sr) || !r.get(3, ch) || !r.get(5, bps) || !r.get(36, ts)) return false;
        if(ch != 0 || bps != 15 || sr == 0 || ts == 0) return false;
        rate = uint32_t(sr); frames = ts;
        return true;
    }

    bool decode(const uint8_t* data, const size_t size, std::vector<int16_t>& pcm, uint32_t& rate)
    {
        if(!data || size < 4 + 4 + 34 || std::memcmp(data, "fLaC", 4) != 0) return false;
        size_t at = 4;
        uint64_t total = 0;
        bool haveInfo = false, last = false;
        while(!last)
        {
            if(at + 4 > size) return false;
            last = (data[at] & 0x80u) != 0;
            const uint32_t type = data[at] & 0x7Fu, len = (uint32_t(data[at + 1]) << 16) | (uint32_t(data[at + 2]) << 8) | data[at + 3];
            at += 4;
            if(at + len > size) return false;
            if(type == 0)
            {
                if(len != 34) return false;
                BitReader r(data + at, len);
                uint64_t minB, maxB, a, b, sr, ch, bps, ts;
                if(!r.get(16, minB) || !r.get(16, maxB) || !r.get(24, a) || !r.get(24, b) || !r.get(20, sr) || !r.get(3, ch) || !r.get(5, bps) || !r.get(36, ts)) return false;
                if(ch != 0 || bps != 15 || maxB != blockSize || sr == 0) return false;
                rate = uint32_t(sr); total = ts; haveInfo = true;
            }
            at += len;
        }
        if(!haveInfo || total == 0 || total > (uint64_t(1) << 32)) return false;
        pcm.clear();
        pcm.reserve(size_t(total));
        std::vector<int32_t> res;
        uint64_t expectNumber = 0;
        while(pcm.size() < total)
        {
            const size_t frameStart = at;
            if(at + 6 > size || data[at] != 0xFF || data[at + 1] != 0xF8) return false;
            const uint32_t sizeCode = data[at + 2] >> 4;
            if((data[at + 2] & 0x0Fu) != 0 || data[at + 3] != 0) return false;
            size_t used = 0; uint64_t number = 0;
            if(!readUtf8(data + at + 4, size - at - 4, used, number) || number != expectNumber) return false;
            size_t p = at + 4 + used;
            uint32_t n;
            if(sizeCode == 12) n = blockSize;
            else if(sizeCode == 6) { if(p + 1 > size) return false; n = uint32_t(data[p]) + 1; p += 1; }
            else if(sizeCode == 7) { if(p + 2 > size) return false; n = ((uint32_t(data[p]) << 8) | data[p + 1]) + 1; p += 2; }
            else return false;
            if(p + 1 > size || crc8(data + at, p - at) != data[p]) return false;
            ++p;
            if(n > total - pcm.size()) return false;
            BitReader r(data + p, size - p);
            uint64_t v;
            if(!r.get(1, v) || v != 0 || !r.get(6, v)) return false;
            const uint32_t type = uint32_t(v);
            if(!r.get(1, v) || v != 0) return false;
            const size_t base = pcm.size();
            pcm.resize(base + n);
            int16_t* x = pcm.data() + base;
            if(type == 0)
            {
                if(!r.get(16, v)) return false;
                std::fill(x, x + n, int16_t(uint16_t(v)));
            }
            else if(type == 1)
            {
                for(uint32_t i = 0; i < n; ++i) { if(!r.get(16, v)) return false; x[i] = int16_t(uint16_t(v)); }
            }
            else if(type >= 8 && type <= 12)
            {
                const int order = int(type) - 8;
                if(n <= uint32_t(order)) return false;
                for(int i = 0; i < order; ++i) { if(!r.get(16, v)) return false; x[i] = int16_t(uint16_t(v)); }
                if(!r.get(2, v) || v != 0 || !r.get(4, v)) return false;
                const uint32_t po = uint32_t(v), pp = 1u << po, per = n >> po;
                if((n & (pp - 1)) != 0 || per <= uint32_t(order)) return false;
                for(uint32_t part = 0; part < pp; ++part)
                {
                    if(!r.get(4, v) || v > uint64_t(maxRiceParam)) return false;
                    const int k = int(v);
                    const uint32_t count = part == 0 ? per - uint32_t(order) : per;
                    const uint32_t first = part == 0 ? uint32_t(order) : part * per;
                    for(uint32_t j = 0; j < count; ++j)
                    {
                        uint32_t q; uint64_t low = 0;
                        if(!r.unary(q) || (k && !r.get(k, low))) return false;
                        const int32_t e = unfold((q << k) | uint32_t(low));
                        const uint32_t i = first + j;
                        int64_t pred;
                        switch(order)
                        {
                            case 0: pred = 0; break;
                            case 1: pred = x[i - 1]; break;
                            case 2: pred = 2 * int64_t(x[i - 1]) - x[i - 2]; break;
                            case 3: pred = 3 * int64_t(x[i - 1]) - 3 * int64_t(x[i - 2]) + x[i - 3]; break;
                            default: pred = 4 * int64_t(x[i - 1]) - 6 * int64_t(x[i - 2]) + 4 * int64_t(x[i - 3]) - x[i - 4]; break;
                        }
                        const int64_t value = pred + e;
                        if(value < -32768 || value > 32767) return false;
                        x[i] = int16_t(value);
                    }
                }
            }
            else return false;
            r.align();
            const size_t end = p + r.bytePos();
            if(end + 2 > size) return false;
            if(crc16(data + frameStart, end - frameStart) != uint16_t((uint16_t(data[end]) << 8) | data[end + 1])) return false;
            at = end + 2;
            ++expectNumber;
        }
        return true;
    }
}
