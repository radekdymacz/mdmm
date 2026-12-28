#include "fnaStream.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

namespace fna::stream
{
    namespace
    {
        constexpr uint32_t kFree = 0, kReady = 1, kDead = 2, kWriting = 3;   // head states (kDead stays as a tombstone so probe chains hold)
        constexpr uint32_t kOpen = 1, kClosing = 2;                          // stream states (0 = free)
        constexpr uint32_t maxSegs = 16, maxInflight = 8;
        constexpr uint32_t playCeiling = 0x7fffffffu;                         // a looping voice stops asking after 13.5 hours
        inline void maxInto(std::atomic<uint32_t>& a, const uint32_t v) { uint32_t o = a.load(std::memory_order_relaxed); while(v > o && !a.compare_exchange_weak(o, v, std::memory_order_relaxed)) {} }
        inline void bump(std::atomic<uint32_t>& a) { a.fetch_add(1, std::memory_order_relaxed); }
    }

    struct Streams::Stream
    {
        std::atomic<uint32_t> state{kFree}, users{0};
        uint32_t frames = 0, loopStart = 0, loopEnd = 0;
    };
    struct Streams::Head
    {
        std::atomic<uint32_t> state{kFree}, users{0};
        uint32_t stream = 0, entry = 0, dir = 0, len = 0, avail = 0;
        int16_t* data = nullptr;   // len + endPadFrames, zero padded
    };
    struct Streams::Ring
    {
        std::atomic<uint32_t> generation{1}, written{0}, consumed{0}, inflight{0};
        std::atomic<bool> fillLock{false};
        struct Seg { uint32_t play = 0, count = 0; } segs[maxSegs];   // out-of-order fills waiting for the gap (filler side)
        uint32_t nseg = 0;
        // audio side
        bool leased = false;
        int32_t stream = -1, head = -1;
        Dir dir = Dir::Forward;
        uint32_t entry = 0, headLen = 0, headAvail = 0, playLength = 0, base = 0, requested = 0, serial = 0, starvedRun = 0;
        int16_t* data = nullptr;
    };
    struct Streams::Counters
    {
        std::atomic<uint32_t> underruns{0}, coldStarts{0}, steals{0}, leaseFails{0}, dropped{0}, stale{0}, peakWait{0};
        std::atomic<uint64_t> bytesRead{0}, headBytes{0};
    };

    Streams::Streams() : m_stats(new Counters) {}
    Streams::~Streams()
    {
        if(m_heads) for(uint32_t i = 0; i < m_cfg.maxHeads; ++i) std::free(m_heads[i].data);
    }

    bool Streams::configure(const Config& c)
    {
        if(c.rings == 0 || c.rings > 4096 || c.chunkFrames == 0 || c.headFrames == 0 || c.ringFrames < guardFrames || c.ringFrames < 2 * c.chunkFrames + endPadFrames
           || c.maxStreams == 0 || c.maxHeads == 0 || c.ringFrames > 0x10000000u) return false;
        if(m_heads) for(uint32_t i = 0; i < m_cfg.maxHeads; ++i) std::free(m_heads[i].data);
        m_streams.reset(); m_heads.reset(); m_rings.reset(); m_ringStore.reset(); m_queue.reset();
        const size_t stride = size_t(c.ringFrames) + guardFrames;
        auto* store = new(std::nothrow) int16_t[stride * c.rings]();
        if(!store) return false;
        m_ringStore.reset(store);
        m_streams.reset(new Stream[c.maxStreams]);
        m_heads.reset(new Head[c.maxHeads]);
        m_rings.reset(new Ring[c.rings]);
        m_queue.reset(new Request[queueSize]);
        m_zeros.reset(new int16_t[guardFrames + maxSpanFrames]());
        for(uint32_t i = 0; i < c.rings; ++i) m_rings[i].data = store + stride * i;
        m_cfg = c;
        m_qHead.store(0); m_qTail.store(0); m_serial = 0; m_coldHead.store(0); m_coldTail.store(0);
        m_stats.reset(new Counters);
        return true;
    }

    size_t Streams::memoryBytes() const
    {
        if(!m_rings) return 0;
        return size_t(m_cfg.rings) * (size_t(m_cfg.ringFrames) + guardFrames) * 2 + size_t(m_stats->headBytes.load());
    }

    // ---- source geometry ---------------------------------------------------------------------------------------------------------------------------------
    uint32_t Streams::lengthOf(const Stream& s, const uint32_t entry, const Dir dir)
    {
        if(dir == Dir::Reverse) return entry + 1;
        if(s.loopEnd && entry < s.loopEnd) return unbounded;
        return s.frames - entry;
    }
    uint32_t Streams::coldTake(uint32_t* const out, const uint32_t maxRecords)
    {
        uint32_t n = 0, h = m_coldHead.load(std::memory_order_relaxed);
        while(n < maxRecords && h != m_coldTail.load(std::memory_order_acquire)) { const uint32_t* r = m_cold + (h % coldSize) * 3; out[3 * n] = r[0]; out[3 * n + 1] = r[1]; out[3 * n + 2] = r[2]; ++n; ++h; }
        m_coldHead.store(h, std::memory_order_release);
        return n;
    }
    uint32_t Streams::frames(const uint32_t id) const { return m_streams && id < m_cfg.maxStreams && m_streams[id].state.load() == kOpen ? m_streams[id].frames : 0; }
    uint32_t Streams::playLength(const uint32_t id, const uint32_t entry, const Dir dir) const
    {
        if(!m_streams || id >= m_cfg.maxStreams || entry >= m_streams[id].frames) return 0;
        return lengthOf(m_streams[id], entry, dir);
    }
    // The next contiguous source run at play index `play`: its first source frame and length (<= maxCount); 0 past the end. Loops wrap at the loop end back to the loop start.
    uint32_t Streams::run(const Stream& s, const uint32_t entry, const Dir dir, const uint32_t play, const uint32_t maxCount, uint32_t& first)
    {
        if(dir == Dir::Reverse)
        {
            if(play > entry) return 0;
            first = entry - play;
            return std::min(maxCount, first + 1);
        }
        if(s.loopEnd && entry < s.loopEnd)
        {
            const uint32_t lead = s.loopEnd - entry, loopLen = s.loopEnd - s.loopStart;
            if(play < lead) { first = entry + play; return std::min(maxCount, lead - play); }
            const uint32_t q = uint32_t((uint64_t(play) - lead) % loopLen);
            first = s.loopStart + q;
            return std::min(maxCount, loopLen - q);
        }
        if(entry + uint64_t(play) >= s.frames) return 0;
        first = entry + play;
        return std::min(maxCount, s.frames - first);
    }

    // ---- message thread ----------------------------------------------------------------------------------------------------------------------------------
    int32_t Streams::open(const uint32_t frames, const uint32_t loopStart, const uint32_t loopEnd)
    {
        if(!m_streams || frames == 0) return -1;
        if(loopEnd)
        {
            if(loopEnd > frames || loopStart >= loopEnd || loopEnd - loopStart < 2 * m_cfg.headFrames) return -1;
        }
        for(uint32_t i = 0; i < m_cfg.maxStreams; ++i)
        {
            Stream& s = m_streams[i];
            if(s.state.load(std::memory_order_acquire) != kFree) continue;
            s.frames = frames; s.loopStart = loopEnd ? loopStart : 0; s.loopEnd = loopEnd; s.users.store(0);
            s.state.store(kOpen, std::memory_order_release);
            return int32_t(i);
        }
        return -1;
    }

    uint32_t Streams::keyHash(const uint32_t stream, const uint32_t entry, const Dir dir)
    {
        uint32_t h = stream * 2654435761u ^ (entry + 0x9e3779b9u) * 2246822519u ^ uint32_t(dir) * 3266489917u;
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
        return h;
    }

    // Probes from the key's slot until a never-used slot. With take, the head's users count is raised (and re-checked: a drop may race), and the caller releases it.
    int32_t Streams::findHead(const uint32_t stream, const uint32_t entry, const Dir dir, const bool take) const
    {
        if(!m_heads) return -1;
        uint32_t i = keyHash(stream, entry, dir) % m_cfg.maxHeads;
        for(uint32_t n = 0; n < m_cfg.maxHeads; ++n, i = (i + 1) % m_cfg.maxHeads)
        {
            Head& h = m_heads[i];
            const uint32_t st = h.state.load(std::memory_order_acquire);
            if(st == kFree) return -1;
            if(st != kReady || h.stream != stream || h.entry != entry || h.dir != uint32_t(dir)) continue;
            if(!take) return int32_t(i);
            h.users.fetch_add(1, std::memory_order_acq_rel);
            if(h.state.load(std::memory_order_acquire) == kReady && h.stream == stream && h.entry == entry && h.dir == uint32_t(dir)) return int32_t(i);
            h.users.fetch_sub(1, std::memory_order_acq_rel);
        }
        return -1;
    }

    bool Streams::putHead(const uint32_t id, const uint32_t entry, const Dir dir, const int16_t* playOrder, uint32_t count)
    {
        if(!m_streams || !playOrder || id >= m_cfg.maxStreams || m_streams[id].state.load() != kOpen || entry >= m_streams[id].frames) return false;
        const uint32_t length = lengthOf(m_streams[id], entry, dir);
        count = std::min({count, m_cfg.headFrames, length});
        if(count == 0) return false;
        dropHead(id, entry, dir);
        // a slot: the first never-used or collectable tombstone on the probe chain
        uint32_t i = keyHash(id, entry, dir) % m_cfg.maxHeads;
        int32_t slot = -1;
        for(uint32_t n = 0; n < m_cfg.maxHeads; ++n, i = (i + 1) % m_cfg.maxHeads)
        {
            Head& h = m_heads[i];
            const uint32_t st = h.state.load(std::memory_order_acquire);
            if(st == kFree || (st == kDead && h.users.load(std::memory_order_acquire) == 0)) { slot = int32_t(i); break; }
        }
        if(slot < 0) return false;
        Head& h = m_heads[slot];
        auto* data = static_cast<int16_t*>(std::calloc(size_t(count) + endPadFrames, 2));
        if(!data) return false;
        std::memcpy(data, playOrder, size_t(count) * 2);
        if(h.data) { m_stats->headBytes -= uint64_t(h.len + endPadFrames) * 2; std::free(h.data); }
        h.state.store(kWriting, std::memory_order_release);
        h.stream = id; h.entry = entry; h.dir = uint32_t(dir); h.len = count; h.data = data;
        h.avail = count + (count >= length ? endPadFrames : 0);   // a head that holds the whole rest of the sample also holds its zero tail
        m_stats->headBytes += uint64_t(count + endPadFrames) * 2;
        h.state.store(kReady, std::memory_order_release);
        return true;
    }

    bool Streams::putHeadFrom(const uint32_t id, const uint32_t entry, const Dir dir, SourceReader& reader)
    {
        if(!m_streams || id >= m_cfg.maxStreams || m_streams[id].state.load() != kOpen || entry >= m_streams[id].frames) return false;
        const uint32_t n = std::min(m_cfg.headFrames, lengthOf(m_streams[id], entry, dir));
        std::vector<int16_t> buf(n);
        gather(id, entry, dir, 0, n, reader, buf.data());
        return putHead(id, entry, dir, buf.data(), n);
    }

    bool Streams::dropHead(const uint32_t id, const uint32_t entry, const Dir dir)
    {
        const int32_t i = findHead(id, entry, dir, false);
        if(i < 0) return false;
        m_heads[i].state.store(kDead, std::memory_order_release);
        return true;
    }
    bool Streams::hasHead(const uint32_t id, const uint32_t entry, const Dir dir) const { return findHead(id, entry, dir, false) >= 0; }

    bool Streams::close(const uint32_t id)
    {
        if(!m_streams || id >= m_cfg.maxStreams || m_streams[id].state.load() != kOpen) return false;
        m_streams[id].state.store(kClosing, std::memory_order_release);
        for(uint32_t i = 0; i < m_cfg.maxHeads; ++i)
            if(m_heads[i].state.load() == kReady && m_heads[i].stream == id) m_heads[i].state.store(kDead, std::memory_order_release);
        return true;
    }

    void Streams::collect()
    {
        if(!m_heads) return;
        for(uint32_t i = 0; i < m_cfg.maxHeads; ++i)
        {
            Head& h = m_heads[i];
            if(h.state.load(std::memory_order_acquire) == kDead && h.users.load(std::memory_order_acquire) == 0 && h.data)
            {
                m_stats->headBytes -= uint64_t(h.len + endPadFrames) * 2;
                std::free(h.data); h.data = nullptr;
            }
        }
        for(uint32_t i = 0; i < m_cfg.maxStreams; ++i)
            if(m_streams[i].state.load() == kClosing && m_streams[i].users.load() == 0) m_streams[i].state.store(kFree, std::memory_order_release);
    }

    // ---- audio thread ------------------------------------------------------------------------------------------------------------------------------------
    void Streams::releaseRing(const uint32_t index)
    {
        Ring& r = m_rings[index];
        if(!r.leased) return;
        r.leased = false;
        r.generation.fetch_add(1, std::memory_order_acq_rel);   // fills in flight for this lease are now stale
        if(r.head >= 0) m_heads[r.head].users.fetch_sub(1, std::memory_order_acq_rel);
        if(r.stream >= 0) m_streams[r.stream].users.fetch_sub(1, std::memory_order_acq_rel);
        r.head = -1; r.stream = -1;
    }

    int32_t Streams::pickRing()
    {
        int32_t oldest = -1;
        for(uint32_t i = 0; i < m_cfg.rings; ++i)
        {
            const Ring& r = m_rings[i];
            if(r.inflight.load(std::memory_order_acquire) != 0) continue;
            if(!r.leased) return int32_t(i);
            if(oldest < 0 || r.serial < m_rings[oldest].serial) oldest = int32_t(i);
        }
        if(oldest >= 0) { releaseRing(uint32_t(oldest)); bump(m_stats->steals); }
        return oldest;
    }

    void Streams::writeRing(Ring& r, const uint32_t play, const int16_t* src, uint32_t count)
    {
        const uint32_t n = m_cfg.ringFrames;
        uint32_t idx = play % n;
        while(count)
        {
            const uint32_t c = std::min(count, n - idx);
            if(src) std::memcpy(r.data + idx, src, size_t(c) * 2); else std::memset(r.data + idx, 0, size_t(c) * 2);
            if(idx < guardFrames)   // the guard copy: slot s < guard also lives at s + ringFrames
            {
                const uint32_t g = std::min(c, guardFrames - idx);
                if(src) std::memcpy(r.data + n + idx, src, size_t(g) * 2); else std::memset(r.data + n + idx, 0, size_t(g) * 2);
            }
            if(src) src += c;
            count -= c; idx += c; if(idx == n) idx = 0;
        }
    }

    bool Streams::push(const Request& q)
    {
        const uint32_t t = m_qTail.load(std::memory_order_relaxed);
        if(t - m_qHead.load(std::memory_order_acquire) >= queueSize) return false;
        m_queue[t % queueSize] = q;
        m_qTail.store(t + 1, std::memory_order_release);
        return true;
    }
    bool Streams::popRequest(Request& out)
    {
        const uint32_t h = m_qHead.load(std::memory_order_relaxed);
        if(h == m_qTail.load(std::memory_order_acquire)) return false;
        out = m_queue[h % queueSize];
        m_qHead.store(h + 1, std::memory_order_release);
        return true;
    }

    // Asks for the next chunks while the ring has room (an ask never overruns frames the voice still reads: the window is [consumed, consumed + ringFrames)).
    void Streams::topUp(Ring& r, const uint32_t index)
    {
        const Stream& s = m_streams[r.stream];
        const uint32_t consumed = r.consumed.load(std::memory_order_relaxed);
        while(r.inflight.load(std::memory_order_relaxed) < maxInflight && r.requested < r.playLength && r.requested < playCeiling)
        {
            uint32_t first = 0;
            const uint32_t cnt = run(s, r.entry, r.dir, r.requested, m_cfg.chunkFrames, first);
            if(cnt == 0) break;
            const bool last = r.playLength != unbounded && r.requested + uint64_t(cnt) >= r.playLength;
            const uint32_t written = r.written.load(std::memory_order_relaxed);
            // A new ask writes the slots of plays one ring length earlier. Those must be played out (below `consumed`) and must not be asks still in flight or landed behind a gap
            // (at or above `written`): otherwise a late old chunk would overwrite newer data (a voice that jumped ahead while asks were out). Asks entirely behind the voice are not made.
            if(uint64_t(r.requested) + cnt <= consumed) break;
            if(uint64_t(r.requested) + cnt + (last ? endPadFrames : 0) > uint64_t(std::min(consumed, written)) + m_cfg.ringFrames) break;
            const uint32_t ahead = written > consumed ? written - consumed : 0;
            Request q;
            q.ring = index; q.generation = r.generation.load(std::memory_order_relaxed); q.stream = uint32_t(r.stream);
            q.first = first; q.count = cnt; q.play = r.requested;
            q.flags = uint32_t(r.dir) | ((ahead < m_cfg.urgentFrames ? 1u : 2u) << 8);
            r.inflight.fetch_add(1, std::memory_order_acq_rel);
            if(!push(q)) { r.inflight.fetch_sub(1, std::memory_order_acq_rel); bump(m_stats->dropped); break; }
            r.requested += cnt;
        }
    }

    Lease Streams::begin(const uint32_t id, const uint32_t entry, const Dir dir)
    {
        Lease none;
        if(!m_rings || id >= m_cfg.maxStreams) return none;
        Stream& s = m_streams[id];
        if(s.state.load(std::memory_order_acquire) != kOpen) return none;
        s.users.fetch_add(1, std::memory_order_acq_rel);
        if(s.state.load(std::memory_order_acquire) != kOpen || entry >= s.frames) { s.users.fetch_sub(1, std::memory_order_acq_rel); return none; }
        const int32_t index = pickRing();
        if(index < 0) { s.users.fetch_sub(1, std::memory_order_acq_rel); bump(m_stats->leaseFails); return none; }
        Ring& r = m_rings[index];
        const int32_t head = findHead(id, entry, dir, true);
        r.stream = int32_t(id); r.head = head; r.entry = entry; r.dir = dir;
        r.playLength = lengthOf(s, entry, dir);
        r.headLen = head >= 0 ? m_heads[head].len : 0;
        r.headAvail = head >= 0 ? m_heads[head].avail : 0;
        r.base = r.headLen; r.requested = r.headLen;
        r.nseg = 0; r.starvedRun = 0; r.serial = ++m_serial; r.leased = true;
        r.consumed.store(0, std::memory_order_relaxed);
        r.written.store(r.headLen, std::memory_order_release);
        if(head < 0)
        {
            bump(m_stats->coldStarts);
            const uint32_t t = m_coldTail.load(std::memory_order_relaxed);
            if(t - m_coldHead.load(std::memory_order_acquire) < coldSize) { uint32_t* r = m_cold + (t % coldSize) * 3; r[0] = id; r[1] = entry; r[2] = uint32_t(dir); m_coldTail.store(t + 1, std::memory_order_release); }
        }
        else   // the head's last frames go into the ring now (before any fill can land) so a block that straddles the boundary is one contiguous span
        {
            const uint32_t t = std::min(r.headLen, maxSpanFrames);
            writeRing(r, r.headLen - t, m_heads[head].data + (r.headLen - t), t);
            r.base = r.headLen - t;
        }
        topUp(r, uint32_t(index));
        Lease l; l.ring = index; l.generation = r.generation.load(std::memory_order_relaxed);
        return l;
    }

    const int16_t* Streams::span(const Lease& lease, const uint32_t pos, const uint32_t count)
    {
        if(!m_rings || lease.ring < 0 || uint32_t(lease.ring) >= m_cfg.rings || count == 0 || count > guardFrames) return nullptr;
        Ring& r = m_rings[lease.ring];
        if(!r.leased || r.generation.load(std::memory_order_relaxed) != lease.generation) { bump(m_stats->underruns); return nullptr; }   // stolen
        if(pos > r.consumed.load(std::memory_order_relaxed)) r.consumed.store(pos, std::memory_order_relaxed);
        if(r.playLength != unbounded && pos >= r.playLength) return m_zeros.get();   // past the end: silence by the data, not an underrun
        if(pos + uint64_t(count) <= r.headAvail) { topUp(r, uint32_t(lease.ring)); return m_heads[r.head].data + pos; }
        // The ring. Nothing in flight can ever cover a voice that is past everything asked: skip the ring forward to where the voice is now.
        if(r.requested < pos && r.inflight.load(std::memory_order_acquire) == 0)
        {
            r.nseg = 0; r.base = pos; r.requested = pos;
            r.written.store(pos, std::memory_order_release);
        }
        topUp(r, uint32_t(lease.ring));
        const uint32_t w = r.written.load(std::memory_order_acquire);
        if(pos >= r.base && pos + uint64_t(count) <= w) { r.starvedRun = 0; return r.data + pos % m_cfg.ringFrames; }
        bump(m_stats->underruns);
        ++r.starvedRun;
        maxInto(m_stats->peakWait, r.starvedRun);
        return nullptr;
    }

    void Streams::end(Lease& lease)
    {
        if(m_rings && lease.ring >= 0 && uint32_t(lease.ring) < m_cfg.rings && m_rings[lease.ring].generation.load(std::memory_order_relaxed) == lease.generation)
            releaseRing(uint32_t(lease.ring));
        lease = Lease{};
    }

    bool Streams::ready(const uint32_t minAhead) const
    {
        if(!m_rings) return true;
        for(uint32_t i = 0; i < m_cfg.rings; ++i)
        {
            const Ring& r = m_rings[i];
            if(!r.leased) continue;
            const uint32_t w = r.written.load(std::memory_order_acquire), c = r.consumed.load(std::memory_order_relaxed);
            if(r.playLength != unbounded && r.requested >= r.playLength && r.inflight.load(std::memory_order_acquire) == 0) continue;   // every frame has landed
            if(w < c || w - c < minAhead) return false;
        }
        return true;
    }

    // ---- disk side ---------------------------------------------------------------------------------------------------------------------------------------
    FillStatus Streams::fill(const uint32_t ringIndex, const uint32_t generation, uint32_t play, uint32_t count, const int16_t* data)
    {
        if(!m_rings || ringIndex >= m_cfg.rings || !data || count == 0) return FillStatus::Invalid;
        Ring& r = m_rings[ringIndex];
        while(r.fillLock.exchange(true, std::memory_order_acquire)) {}
        FillStatus st = FillStatus::Ok;
        if(r.generation.load(std::memory_order_acquire) != generation) { st = FillStatus::Stale; bump(m_stats->stale); }
        else
        {
            uint32_t w = r.written.load(std::memory_order_relaxed);
            if(uint64_t(play) + count <= w) st = FillStatus::Duplicate;
            else
            {
                if(play < w) { data += w - play; count -= w - play; play = w; }
                const bool last = r.playLength != unbounded && uint64_t(play) + count >= r.playLength;
                const uint32_t pad = last ? endPadFrames : 0;
                if(uint64_t(play) + count + pad > uint64_t(r.consumed.load(std::memory_order_relaxed)) + m_cfg.ringFrames) st = FillStatus::Invalid;
                else
                {
                    writeRing(r, play, data, count);
                    if(pad) writeRing(r, play + count, nullptr, pad);
                    const uint32_t total = count + pad;
                    m_stats->bytesRead += uint64_t(count) * 2;
                    if(play == w)
                    {
                        w = play + total;
                        for(bool again = true; again;)   // fills that arrived early now join
                        {
                            again = false;
                            for(uint32_t k = 0; k < r.nseg; ++k)
                                if(r.segs[k].play <= w) { w = std::max(w, r.segs[k].play + r.segs[k].count); r.segs[k] = r.segs[--r.nseg]; again = true; break; }
                        }
                        r.written.store(w, std::memory_order_release);
                    }
                    else if(r.nseg < maxSegs)
                    {
                        r.segs[r.nseg++] = {play, total};
                        // landed chunks behind a gap are contiguous: coalesce them, so the list holds at most one entry per gap (a gap is a request in flight, at most 8)
                        for(bool again = true; again;)
                        {
                            again = false;
                            for(uint32_t a = 0; a < r.nseg && !again; ++a)
                                for(uint32_t b = 0; b < r.nseg && !again; ++b)
                                    if(a != b && r.segs[a].play + r.segs[a].count == r.segs[b].play) { r.segs[a].count += r.segs[b].count; r.segs[b] = r.segs[--r.nseg]; again = true; }
                        }
                    }
                    else st = FillStatus::Invalid;
                }
            }
        }
        uint32_t f = r.inflight.load(std::memory_order_relaxed);
        while(f && !r.inflight.compare_exchange_weak(f, f - 1, std::memory_order_acq_rel)) {}
        r.fillLock.store(false, std::memory_order_release);
        return st;
    }

    void Streams::gather(const uint32_t id, const uint32_t entry, const Dir dir, const uint32_t play, const uint32_t count, SourceReader& reader, int16_t* out)
    {
        std::memset(out, 0, size_t(count) * 2);
        if(!m_streams || id >= m_cfg.maxStreams) return;
        const Stream& s = m_streams[id];
        std::vector<int16_t> tmp;
        for(uint32_t done = 0; done < count;)
        {
            uint32_t first = 0;
            const uint32_t n = run(s, entry, dir, play + done, count - done, first);
            if(n == 0) break;   // past the end: zeros
            tmp.resize(n);
            const uint32_t from = dir == Dir::Reverse ? first - n + 1 : first;
            if(reader.read(id, from, n, tmp.data()))
            {
                if(dir == Dir::Reverse) std::reverse(tmp.begin(), tmp.end());
                std::memcpy(out + done, tmp.data(), size_t(n) * 2);
            }
            done += n;
        }
    }

    FillStatus Streams::serve(const Request& q, SourceReader& reader)
    {
        m_scratch.assign(q.count, 0);
        const uint32_t from = q.dir() == Dir::Reverse ? q.first - q.count + 1 : q.first;
        if(!reader.read(q.stream, from, q.count, m_scratch.data())) std::fill(m_scratch.begin(), m_scratch.end(), int16_t(0));
        else if(q.dir() == Dir::Reverse) std::reverse(m_scratch.begin(), m_scratch.end());
        return fill(q.ring, q.generation, q.play, q.count, m_scratch.data());
    }

    size_t Streams::pump(SourceReader& reader, const size_t maxRequests)
    {
        size_t n = 0; Request q;
        while(n < maxRequests && popRequest(q)) { serve(q, reader); ++n; }
        return n;
    }

    Stats Streams::stats() const
    {
        Stats s;
        if(!m_stats) return s;
        s.underruns = m_stats->underruns; s.coldStarts = m_stats->coldStarts; s.steals = m_stats->steals; s.leaseFails = m_stats->leaseFails;
        s.droppedRequests = m_stats->dropped; s.staleFills = m_stats->stale; s.peakWaitBlocks = m_stats->peakWait;
        s.bytesRead = m_stats->bytesRead; s.headBytes = m_stats->headBytes;
        if(m_rings) for(uint32_t i = 0; i < m_cfg.rings; ++i) if(m_rings[i].leased) ++s.ringsInUse;
        return s;
    }
}
