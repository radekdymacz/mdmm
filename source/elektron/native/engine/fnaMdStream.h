#pragma once

// MD SAMPLE streaming (docs/STREAMING.md S3): the word provider of the sample player over the streaming core (fnaStream.h).
//
// The stream's "frames" are half-words: frame 2w is the low 16 bits of packed word w, frame 2w + 1 its high 8 bits (a word is two 12-bit codes, 24 bits), so a run of words is a
// contiguous span and the player's own arithmetic runs on the very words the in-RAM bank holds. Stream word w is bank word `base + w`; every address outside the stream reads the
// bank's pad word (0x7ff7ff), as a read outside a region does in RAM.
//
// A run is served from the voice's lease when it lies ahead of the last one in the lease's direction; any other run (the loop wrap, a retrigger back to the start position, a
// change of direction, a first run) re-seats the lease at the run (stream::Streams::begin at that entry, so a head there makes it instant). Live, a run that is not resident is
// a starved block: the player renders from pad words and `endBlock` replaces the result with a 32-sample fade out (first starved block) or silence, and the first good block after
// fades in. Offline (an export) a wait hook is installed: the provider calls it until the disk has delivered, so a streamed render equals the in-RAM one.

#include "fnaMdSamplePlayer.h"
#include "fnaStream.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace fna
{
    class MdStreamReader final : public MdWordProvider
    {
    public:
        static constexpr uint32_t padWord = 0x7ff7ff;
        using WaitFn = void (*)(void*);

        // `base` is the bank word of stream word 0 (the region's startWord), `words` the stream's length in words.
        void setup(stream::Streams* streams, const uint32_t streamId, const int64_t base, const int64_t words)
        {
            release();
            m_streams = streams; m_stream = streamId; m_base = base; m_words = words;
            m_prevStarved = false; m_last = 0; m_reseats = 0;
        }
        [[nodiscard]] bool matches(const stream::Streams* streams, const uint32_t streamId, const int64_t base, const int64_t words) const { return m_streams == streams && m_stream == streamId && m_base == base && m_words == words; }
        void setOfflineWait(const WaitFn fn, void* context) { m_wait = fn; m_context = context; }
        void release() { if(m_streams && m_lease.valid()) m_streams->end(m_lease); m_lease = stream::Lease{}; m_lastPlay = 0; }
        [[nodiscard]] uint32_t reseats() const { return m_reseats; }
        [[nodiscard]] bool starved() const { return m_starvedNow; }

        // The packed words of a sample as stream frames (message thread): [lo16, hi8] per word.
        static void packWords(const uint32_t* words, const size_t count, std::vector<int16_t>& frames)
        {
            frames.resize(count * 2);
            for(size_t i = 0; i < count; ++i) { frames[2 * i] = int16_t(uint16_t(words[i] & 0xffffu)); frames[2 * i + 1] = int16_t((words[i] >> 16) & 0xffu); }
        }

        void beginBlock() override { m_starvedNow = false; m_have = false; }

        void window(const int64_t first, const int64_t count, const bool reverse) override
        {
            m_have = false;
            if(!m_streams) { m_starvedNow = true; return; }
            const int64_t r0 = first - m_base, r1 = r0 + count;
            const int64_t c0 = std::max<int64_t>(r0, 0), c1 = std::min(r1, m_words);
            if(c1 <= c0) return;   // entirely pad
            const auto f0 = uint32_t(2 * c0), cnt = uint32_t(2 * (c1 - c0)), top = uint32_t(2 * c1 - 1);
            const int16_t* p = nullptr;
            for(uint32_t attempt = 0; attempt < 4000000u; ++attempt)
            {
                p = read(f0, cnt, top, reverse);
                if(p || !m_wait) break;
                m_wait(m_context);
            }
            if(!p) { m_starvedNow = true; return; }
            m_data = p; m_c0 = c0; m_c1 = c1; m_rev = reverse; m_have = true;
        }

        [[nodiscard]] uint32_t word(const int64_t address) const override
        {
            const int64_t rel = address - m_base;
            if(!m_have || rel < m_c0 || rel >= m_c1) return padWord;
            if(!m_rev)
            {
                const size_t k = size_t(2 * (rel - m_c0));
                return uint32_t(uint16_t(m_data[k])) | (uint32_t(uint16_t(m_data[k + 1]) & 0xffu) << 16);
            }
            const size_t hi = size_t(2 * (m_c1 - 1 - rel));   // reverse spans run from the highest frame down
            return uint32_t(uint16_t(m_data[hi + 1])) | (uint32_t(uint16_t(m_data[hi]) & 0xffu) << 16);
        }

        void endBlock(int32_t* out) override
        {
            if(m_starvedNow)
            {
                for(int i = 0; i < 32; ++i) out[i] = m_prevStarved ? 0 : int32_t((int64_t(m_last) * (31 - i)) / 32);
                m_last = 0;
            }
            else
            {
                if(m_prevStarved) for(int i = 0; i < 32; ++i) out[i] = int32_t((int64_t(out[i]) * (i + 1)) / 32);
                m_last = out[31];
            }
            m_prevStarved = m_starvedNow;
        }

    private:
        const int16_t* read(const uint32_t f0, const uint32_t cnt, const uint32_t top, const bool reverse)
        {
            if(!reverse)
            {
                if(m_lease.valid() && !m_leaseRev && f0 >= m_entry && f0 - m_entry >= m_lastPlay)
                {
                    m_lastPlay = f0 - m_entry;
                    return m_streams->span(m_lease, m_lastPlay, cnt);
                }
                reseat(f0, false);
                return m_lease.valid() ? m_streams->span(m_lease, 0, cnt) : nullptr;
            }
            if(m_lease.valid() && m_leaseRev && m_entry >= top && m_entry - top >= m_lastPlay)
            {
                m_lastPlay = m_entry - top;
                return m_streams->span(m_lease, m_lastPlay, cnt);
            }
            reseat(top, true);
            return m_lease.valid() ? m_streams->span(m_lease, 0, cnt) : nullptr;
        }
        void reseat(const uint32_t entry, const bool reverse)
        {
            release();
            m_lease = m_streams->begin(m_stream, entry, reverse ? stream::Dir::Reverse : stream::Dir::Forward);
            m_entry = entry; m_leaseRev = reverse; m_lastPlay = 0; ++m_reseats;
        }

        stream::Streams* m_streams = nullptr; stream::Lease m_lease;
        uint32_t m_stream = 0, m_entry = 0, m_lastPlay = 0, m_reseats = 0;
        int64_t m_base = 0, m_words = 0, m_c0 = 0, m_c1 = 0;
        const int16_t* m_data = nullptr;
        bool m_leaseRev = false, m_rev = false, m_have = false, m_starvedNow = false, m_prevStarved = false;
        int32_t m_last = 0;
        WaitFn m_wait = nullptr; void* m_context = nullptr;
    };
}
