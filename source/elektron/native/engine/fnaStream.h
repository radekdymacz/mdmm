#pragma once

// Sample disk streaming, engine core (docs/STREAMING.md, milestone S1). Host-neutral: heads, per-voice rings, the per-block span lease, request records, stats and the offline
// gate. No disk, no thread and no player lives here; a host (the simulated disk in fnaStreamSim.h, the web stream Worker in S5, the native disk service in S7) pops requests
// and calls fill(). Units are mono int16 frames; the packed MD words of S3 reuse the same machinery with their own unit width.
//
// Threads. "message": configure, open, close, putHead, dropHead, collect (never while a lease is live in a render). "audio": begin, span, end, ready; they allocate nothing, take
// no lock and read no file. "disk": popRequest (one consumer at a time), fill (any thread; calls for one ring serialise on a spin flag the audio thread never takes), serve, pump.
// A ring is only reused when no request for it is in flight, so a late fill can never write into a ring that another voice owns; a fill for a released lease is dropped by its
// generation.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna::stream
{
    constexpr uint32_t maxSpanFrames = 2056;        // 32 frames x 64 (six octaves up) + 8: the most one 32-frame engine block reads
    constexpr uint32_t guardFrames = 4096;          // mirrored after the end of every ring so a span is always contiguous
    constexpr uint32_t endPadFrames = maxSpanFrames; // zeros after the last real frame of a non-looping sample
    constexpr uint32_t queueSize = 1024;            // request records, one SPSC queue per Streams
    constexpr uint32_t unbounded = 0xFFFFFFFFu;     // play length of a looping stream

    enum class Dir : uint32_t { Forward = 0, Reverse = 1 };
    enum class FillStatus : uint8_t { Ok, Stale, Duplicate, Invalid };

    struct Config
    {
        uint32_t rings = 256;          // most streaming voices
        uint32_t ringFrames = 65536;
        uint32_t chunkFrames = 16384;  // refill chunk
        uint32_t headFrames = 16384;
        uint32_t maxStreams = 1024;
        uint32_t maxHeads = 4096;
        uint32_t urgentFrames = 8820;  // a ring with less than this ahead asks with priority 1 (200 ms at 1x)
    };

    // One record per refill, 7 x uint32 (the ABI of fna_stream_requests). `first` is the SOURCE frame of the run and `count` its length; a Reverse run reads the `count` frames
    // ending at `first` (first - count + 1 .. first) and hands them to fill() in play order (reversed). `play` is the play-order index of the run's first frame.
    struct Request
    {
        uint32_t ring = 0, generation = 0, stream = 0, first = 0, count = 0, flags = 0 /* direction | priority << 8 */, play = 0;
        [[nodiscard]] Dir dir() const { return Dir(flags & 0xffu); }
        [[nodiscard]] uint32_t priority() const { return flags >> 8; }   // 1 urgent, 2 normal
    };

    struct Lease
    {
        int32_t ring = -1;
        uint32_t generation = 0;
        [[nodiscard]] bool valid() const { return ring >= 0; }
    };

    struct Stats
    {
        uint32_t underruns = 0;      // starved span calls (live)
        uint32_t coldStarts = 0;     // begin() with no head behind it
        uint32_t steals = 0;         // oldest lease taken for a new voice
        uint32_t leaseFails = 0;     // begin() found no ring (all busy or in flight)
        uint32_t droppedRequests = 0;// queue full, asked again next block
        uint32_t staleFills = 0;     // late fills of a released lease
        uint32_t peakWaitBlocks = 0; // longest run of starved blocks of one ring
        uint32_t ringsInUse = 0;
        uint64_t bytesRead = 0;      // filled into rings
        uint64_t headBytes = 0;
    };

    // The source of a simulated or real disk: `count` frames of stream `stream` from source frame `first` upward, in file order. False = unreadable.
    class SourceReader
    {
    public:
        virtual ~SourceReader() = default;
        virtual bool read(uint32_t stream, uint32_t first, uint32_t count, int16_t* out) = 0;
    };

    class Streams
    {
    public:
        Streams();
        ~Streams();
        Streams(const Streams&) = delete;
        Streams& operator=(const Streams&) = delete;

        // ---- message thread ------------------------------------------------------------------------------------------------------------------------------------
        bool configure(const Config& config);                      // allocates the rings (counts against the pool budget); false = invalid or no memory
        [[nodiscard]] const Config& config() const { return m_cfg; }
        [[nodiscard]] size_t memoryBytes() const;                  // rings + heads, for the budget
        // Registers a streamed sample (no PCM). Loop is [loopStart, loopEnd) or none (loopEnd 0). -1 when a loop is shorter than two heads: that sample stays whole in RAM.
        int32_t open(uint32_t frames, uint32_t loopStart = 0, uint32_t loopEnd = 0);
        bool close(uint32_t id);                                   // after no lease names it (collect() frees the slot)
        // A head is the first frames after an entry point in PLAY order (forward: file order from `entry`; reverse: downward from `entry`, loop wrap included). `count` is clamped to
        // the head length and the play length. Replaces a head of the same key.
        bool putHead(uint32_t id, uint32_t entry, Dir dir, const int16_t* playOrder, uint32_t count);
        bool putHeadFrom(uint32_t id, uint32_t entry, Dir dir, SourceReader& reader);   // reads it from a source (hosts, tests)
        bool dropHead(uint32_t id, uint32_t entry, Dir dir);
        [[nodiscard]] bool hasHead(uint32_t id, uint32_t entry, Dir dir) const;
        void collect();                                            // frees dropped heads and closed streams nobody leases

        // ---- audio thread --------------------------------------------------------------------------------------------------------------------------------------
        // Leases a ring for a voice starting at `entry` (steals the oldest streaming voice when all are in use). Invalid lease = none available: the voice is silent.
        Lease begin(uint32_t id, uint32_t entry, Dir dir);
        // One call per voice per block. `pos` is the play-order index of the block's first source frame, `count` <= guardFrames. Returns `count` contiguous frames or null (underrun,
        // a stolen lease): the player then renders silence for the block (32-frame fades are the player's, S2). Frames past the end of a non-looping sample read as zeros.
        const int16_t* span(const Lease& lease, uint32_t pos, uint32_t count);
        void end(Lease& lease);
        // Offline gate (3.4): true when every leased ring holds `minAhead` frames beyond its last span position (pass 2 * (ceil(increment x frames) + 4)) or has all its data.
        [[nodiscard]] bool ready(uint32_t minAhead) const;

        // ---- disk side ------------------------------------------------------------------------------------------------------------------------------------------
        bool popRequest(Request& out);                             // single consumer
        [[nodiscard]] uint32_t pending() const { return m_qTail.load(std::memory_order_acquire) - m_qHead.load(std::memory_order_acquire); }   // queued request records (any thread)
        FillStatus fill(uint32_t ring, uint32_t generation, uint32_t play, uint32_t count, const int16_t* playOrder);
        // Reads a request from `reader`, reverses a reverse run, and fills it. An unreadable run fills zeros (silence, never a hang).
        FillStatus serve(const Request& request, SourceReader& reader);
        size_t pump(SourceReader& reader, size_t maxRequests = size_t(-1));   // offline: serve every queued request now
        [[nodiscard]] Stats stats() const;
        // Play-order frames [play, play + count) of a stream from entry as `reader` holds them (zeros past the end): what a head or a fill carries.
        void gather(uint32_t id, uint32_t entry, Dir dir, uint32_t play, uint32_t count, SourceReader& reader, int16_t* out);
        // Cold starts since the last take: one record {stream, entry, direction} per begin() that found no head (a small ring, oldest dropped when full). An offline export reads it to
        // learn which heads it lacks and renders again with them (docs/STREAMING.md section 14). Message thread.
        uint32_t coldTake(uint32_t* out3, uint32_t maxRecords);
        [[nodiscard]] uint32_t frames(uint32_t id) const;   // the stream's length in frames, 0 for a free id
        [[nodiscard]] uint32_t playLength(uint32_t id, uint32_t entry, Dir dir) const;

    private:
        struct Stream; struct Head; struct Ring;
        struct Counters;
        static uint32_t run(const Stream& s, uint32_t entry, Dir dir, uint32_t play, uint32_t maxCount, uint32_t& first);
        static uint32_t lengthOf(const Stream& s, uint32_t entry, Dir dir);
        static uint32_t keyHash(uint32_t stream, uint32_t entry, Dir dir);
        int32_t findHead(uint32_t stream, uint32_t entry, Dir dir, bool take) const;
        int32_t pickRing();
        void releaseRing(uint32_t index);
        void topUp(Ring& r, uint32_t index);
        void writeRing(Ring& r, uint32_t play, const int16_t* src, uint32_t count);
        bool push(const Request& q);

        Config m_cfg;
        std::unique_ptr<Stream[]> m_streams;
        std::unique_ptr<Head[]> m_heads;
        std::unique_ptr<Ring[]> m_rings;
        std::unique_ptr<int16_t[]> m_ringStore;
        std::unique_ptr<int16_t[]> m_zeros;
        std::unique_ptr<Request[]> m_queue;
        std::atomic<uint32_t> m_qHead{0}, m_qTail{0};
        uint32_t m_serial = 0;
        std::unique_ptr<Counters> m_stats;
        std::vector<int16_t> m_scratch;   // disk side only
        static constexpr uint32_t coldSize = 64;
        uint32_t m_cold[coldSize * 3] = {};
        std::atomic<uint32_t> m_coldHead{0}, m_coldTail{0};
    };
}
