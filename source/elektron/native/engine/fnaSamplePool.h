#pragma once

// The sample pool of the instrument packs (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 3.1): mono 16-bit PCM buffers by a 64-bit key (the first 16 hex digits of the sample hash),
// allocated and freed on the message thread only. The MULTI plans and the WAVE tables read their audio from here; a plan keeps a shared pointer to each buffer it reads,
// so dropping a key never pulls a buffer from under a sounding voice.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <cstdlib>
#include <new>
#include <unordered_map>
#include <vector>

namespace fna
{
    // ---- the sample pool ---------------------------------------------------------------------------------------------------------------------------------
    struct PoolBuffer
    {
        uint64_t key = 0;
        uint32_t rate = 44100;
        std::vector<int16_t> pcm;   // mono
        // A streamed sample (docs/STREAMING.md): no PCM here, only what the MULTI zone needs to read it through the streaming core. `frames` and the loop are those of the stream
        // file (a loop sample streams the plan's baked copy); the edge frames are file frame 0 and file frame loopStart - 1 (fnaMulti.h).
        bool streamed = false; uint32_t stream = 0, frames = 0, loopStart = 0, loopEnd = 0; int16_t edgeFirst = 0, edgeLoopPre = 0;
    };

    class SamplePool
    {
    public:
        static constexpr size_t maxBuffers = 4096;
        static constexpr size_t maxFrames = size_t(1) << 26;   // 67 M frames: the largest sample the pool accepts
        // The byte budget is data, set by the host (Session::setSampleBudget): a desktop host from physical RAM (fnaPhysicalMemory.h), the browser page from its surface and
        // device memory (fna_set_sample_budget). This default (256 MiB) is what tests and an unconfigured session get. A put over the budget fails and changes nothing.
        static constexpr size_t maxBytes = size_t(256) << 20;
        static constexpr size_t hardCeilingBytes = size_t(3) << 30;   // 3 GiB: size_t is 32 bits in the browser module
        void setBudget(const size_t bytes) { m_budget = std::min(bytes, hardCeilingBytes); }
        [[nodiscard]] size_t budget() const { return m_budget; }
        // Copies `frames` mono frames (or `channels` interleaved, mixed down). False for an empty or oversized buffer or a full pool. Replaces an existing key.
        bool put(const uint64_t key, const uint32_t rate, const uint32_t frames, const int16_t* pcm, const uint32_t channels = 1)
        {
            if(!pcm || frames == 0 || frames > maxFrames || channels == 0 || channels > 2 || rate < 8000 || rate > 192000) return false;
            if(m_map.size() >= maxBuffers && !m_map.count(key)) return false;
            const auto old = m_map.find(key);
            const size_t held = m_bytes - (old == m_map.end() ? 0 : old->second->pcm.size() * 2);
            if(held + size_t(frames) * 2 + pendingBytes() > m_budget) return false;
#ifdef __EMSCRIPTEN__
            // The browser module has no exceptions: a failed memory.grow inside new would abort it. Probe the allocation first (the page's budget can exceed what the device grants); the probe is freed at once and the copy below reuses it.
            { void* probe = std::malloc(size_t(frames) * 2 + 64); if(!probe) return false; std::free(probe); }
#endif
            std::shared_ptr<PoolBuffer> buffer;
            try { buffer = std::make_shared<PoolBuffer>(); buffer->pcm.resize(frames); } catch(const std::bad_alloc&) { return false; }   // no exception leaves the pool
            buffer->key = key; buffer->rate = rate;
            if(channels == 1) std::copy(pcm, pcm + frames, buffer->pcm.begin());
            else for(uint32_t i = 0; i < frames; ++i) buffer->pcm[i] = int16_t((int(pcm[2 * i]) + int(pcm[2 * i + 1])) / 2);
            try { m_map[key] = std::move(buffer); } catch(const std::bad_alloc&) { return false; }
            m_bytes = held + size_t(frames) * 2;
            return true;
        }
        // ---- a put in slices (begin / append / end): the browser worklet runs a message turn on the render thread, so a long sample arrives in slices of about 1 MiB, one per
        // turn, into a buffer reserved at begin (the heap grows once, there; no fill) and is committed at the end. One put in flight; the reserved bytes count against the budget.
        // `frames` is the mono frame count; a stereo put sends interleaved pairs (mixed down on the way in). False changes nothing.
        bool beginPut(const uint64_t key, const uint32_t rate, const uint32_t frames, const uint32_t channels = 1)
        {
            abortPut();
            if(frames == 0 || frames > maxFrames || channels == 0 || channels > 2 || rate < 8000 || rate > 192000) return false;
            if(m_map.size() >= maxBuffers && !m_map.count(key)) return false;
            const auto old = m_map.find(key);
            const size_t held = m_bytes - (old == m_map.end() ? 0 : old->second->pcm.size() * 2);
            if(held + size_t(frames) * 2 > m_budget) return false;
#ifdef __EMSCRIPTEN__
            { void* probe = std::malloc(size_t(frames) * 2 + 64); if(!probe) return false; std::free(probe); }
#endif
            try { m_pending = std::make_shared<PoolBuffer>(); m_pending->pcm.reserve(frames); } catch(const std::bad_alloc&) { m_pending.reset(); return false; }
            m_pending->key = key; m_pending->rate = rate; m_pendingFrames = frames; m_pendingChannels = channels; m_pendingCarry = false;
            return true;
        }
        // `count` int16 values (mono: frames; stereo: 2 per frame, any split: an odd value is carried to the next slice). False (and the put is dropped) when it would pass `frames`.
        bool appendPut(const int16_t* pcm, const uint32_t count)
        {
            if(!m_pending || (!pcm && count)) { abortPut(); return false; }
            auto& out = m_pending->pcm;
            if(m_pendingChannels == 1)
            {
                if(out.size() + count > m_pendingFrames) { abortPut(); return false; }
                out.insert(out.end(), pcm, pcm + count);
                return true;
            }
            uint32_t i = 0;
            if(m_pendingCarry && count) { if(out.size() + 1 > m_pendingFrames) { abortPut(); return false; } out.push_back(int16_t((int(m_pendingLeft) + int(pcm[0])) / 2)); m_pendingCarry = false; i = 1; }
            const uint32_t pairs = (count - i) / 2;
            if(out.size() + pairs > m_pendingFrames) { abortPut(); return false; }
            for(uint32_t k = 0; k < pairs; ++k) out.push_back(int16_t((int(pcm[i + 2 * k]) + int(pcm[i + 2 * k + 1])) / 2));
            if((count - i) & 1u) { m_pendingLeft = pcm[count - 1]; m_pendingCarry = true; }
            return true;
        }
        bool endPut()
        {
            if(!m_pending || m_pending->pcm.size() != m_pendingFrames || m_pendingCarry) { abortPut(); return false; }
            const uint64_t key = m_pending->key;
            const auto old = m_map.find(key);
            const size_t held = m_bytes - (old == m_map.end() ? 0 : old->second->pcm.size() * 2);
            const size_t bytes = m_pending->pcm.size() * 2;
            try { m_map[key] = std::move(m_pending); } catch(const std::bad_alloc&) { abortPut(); return false; }
            m_pending.reset();
            m_bytes = held + bytes;
            return true;
        }
        void abortPut() { m_pending.reset(); m_pendingCarry = false; }
        [[nodiscard]] bool putPending() const { return m_pending != nullptr; }

        // Registers a streamed sample under `key` (no PCM; counts nothing against the budget). Replaces an existing key.
        bool putStreamed(const uint64_t key, const uint32_t rate, const uint32_t stream, const uint32_t frames, const uint32_t loopStart, const uint32_t loopEnd, const int16_t edgeFirst, const int16_t edgeLoopPre)
        {
            if(frames < 2 || rate < 8000 || rate > 192000 || (loopEnd && (loopEnd > frames || loopStart >= loopEnd))) return false;
            if(m_map.size() >= maxBuffers && !m_map.count(key)) return false;
            std::shared_ptr<PoolBuffer> b;
            try { b = std::make_shared<PoolBuffer>(); } catch(const std::bad_alloc&) { return false; }
            b->key = key; b->rate = rate; b->streamed = true; b->stream = stream; b->frames = frames; b->loopStart = loopEnd ? loopStart : 0; b->loopEnd = loopEnd; b->edgeFirst = edgeFirst; b->edgeLoopPre = edgeLoopPre;
            const auto old = m_map.find(key);
            if(old != m_map.end()) m_bytes -= old->second->pcm.size() * 2;
            try { m_map[key] = std::move(b); } catch(const std::bad_alloc&) { return false; }
            return true;
        }
        bool drop(const uint64_t key) { const auto it = m_map.find(key); if(it == m_map.end()) return false; m_bytes -= it->second->pcm.size() * 2; m_map.erase(it); return true; }
        void clear() { m_map.clear(); m_bytes = 0; m_pending.reset(); }
        [[nodiscard]] std::shared_ptr<const PoolBuffer> get(const uint64_t key) const
        {
            const auto it = m_map.find(key);
            return it == m_map.end() ? nullptr : std::shared_ptr<const PoolBuffer>(it->second);
        }
        [[nodiscard]] size_t count() const { return m_map.size(); }
        [[nodiscard]] size_t bytes() const { return m_bytes; }
    private:
        std::unordered_map<uint64_t, std::shared_ptr<PoolBuffer>> m_map;
        [[nodiscard]] size_t pendingBytes() const { return m_pending ? size_t(m_pendingFrames) * 2 : 0; }
        std::shared_ptr<PoolBuffer> m_pending;
        uint32_t m_pendingFrames = 0, m_pendingChannels = 1; int16_t m_pendingLeft = 0; bool m_pendingCarry = false;
        size_t m_bytes = 0;
        size_t m_budget = maxBytes;
    };
}
