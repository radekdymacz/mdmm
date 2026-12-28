#pragma once

// Sample disk streaming for the native hosts (Standalone, AU, VST3, CLAP; docs/STREAMING.md milestones S7 and S8). One NativeStreams per plug-in instance sits between the host's
// sample routes and the engine: a long mono sample (the host's engine copy above the streaming threshold, 8 MiB by default) is written once to the shared cache as
// `stream/<key>.fnas`, registered in the host's SamplePool as a streamed buffer (no PCM in RAM) and read from disk by the process-wide read threads while a voice plays. The page and
// the project know nothing about it: a sample is a key, whether it streams is host state.
//
// Message thread only (the host calls it under its document lock), except where noted. The audio thread never calls into here.
//
//   put / putFlac       register a sample as streamed (put: PCM from the page; putFlac: the embedded FLAC of a DAW state, decoded into the cache unless the cache already has it)
//   refreshHeads        loads a head (the first frames after each entry point) for every streamed sample and drops heads no entry point names any more
//   promoteForPlan      a plan that needs a streamed sample whole (a sustain loop, a WAVE table, a granular source: section 2.1) gets it back in RAM before the plan is built
//   embedded / collect  the FLAC of every streamed sample, for the DAW state (O1 = B) and for "Collect samples"
//   beginOffline        a separate Streams for an offline render (export), with the streamed samples mirrored under the same ids and every head resident; Offline::gate waits for the disk

#include "fnaSamplePool.h"
#include "fnaSession.h"
#include "fnaStream.h"
#include "fnaStreamDisk.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fna::stream::native
{
    struct Options
    {
        std::filesystem::path cacheDir;                       // empty = disk::Store::defaultRoot()
        uint64_t cacheCapBytes = uint64_t(20) << 30;          // 20 GiB, least recently used files go first
        size_t thresholdBytes = size_t(8) << 20;              // stream a sample whose engine copy is larger than this (section 2.1)
        Config config;                                        // native sizes: 256 rings of 65,536 frames, 16,384-frame heads and chunks
        bool useService = true;                               // false: no read threads (tests that pump by hand)
        size_t readThreads = 2;
    };

    struct EntryPoint
    {
        uint32_t entry = 0; bool reverse = false;
        bool operator==(const EntryPoint& o) const { return entry == o.entry && reverse == o.reverse; }
    };
    using EntryFn = std::function<std::vector<EntryPoint>(uint64_t key)>;   // the document's entry points of a pool key (core::streamEntryPointsMulti)

    // The MD SAMPLE entry points of a slot (core::streamEntryPointsMd): the slot's length in samples and its loop start.
    using MdEntryFn = std::function<std::vector<EntryPoint>(uint32_t slot, int64_t length, int64_t loop)>;

    // One embedded sample. A pool sample: key, rate, frames. An MD slot (`md`): the packed words as half-word frames in the FLAC, with the slot and what the bank needs.
    struct Embedded
    {
        uint64_t key = 0; uint32_t rate = 44100; uint64_t frames = 0;
        bool md = false; uint32_t slot = 0; int64_t length = 0, loop = -1; int32_t rateScale = 0;
        std::vector<uint8_t> flac;
    };

    // A streamed MD slot as the host's asset needs it.
    struct MdStreamed { int32_t id = -1; int64_t words = 0; uint64_t key = 0; };

    struct Report
    {
        Stats stats;
        size_t streams = 0, headsResident = 0;
        uint64_t diskReads = 0, diskBytes = 0, cacheBytes = 0, memoryBytes = 0;
    };

    // What an offline render needs of the plug-in's streams, copied on the message thread (the render thread owns nothing of the live instance): every streamed sample with its
    // stream id, its file and the entry points the project names.
    struct OfflineSource
    {
        struct Sample { uint64_t key = 0; int32_t id = -1; uint64_t frames = 0; std::shared_ptr<disk::File> file; std::vector<EntryPoint> entries; };
        std::vector<Sample> samples;
        Config config;
    };

    // The wait of an offline render: the render session's own Streams, answered on the calling thread.
    class Offline
    {
    public:
        // Serves requests until every streaming voice holds what a host block of `blockFrames` can read at up to 16x pitch. False = the disk answered nothing and the gate is still shut
        // (a hung read); the render then goes on and the underrun counter tells.
        bool gate(uint32_t blockFrames);
        [[nodiscard]] Stats stats() const;
        [[nodiscard]] uint64_t waits() const { return m_waits; }
        [[nodiscard]] size_t streams() const { return m_mirrored; }
    private:
        friend class NativeStreams;
        static void waitHook(void* self);   // the MD player's wait while a run is not resident: serve the queue
        Session* m_session = nullptr;
        std::unique_ptr<disk::Client> m_client;
        uint64_t m_waits = 0;
        size_t m_mirrored = 0;
    };

    class NativeStreams
    {
    public:
        NativeStreams(Session& session, SamplePool& pool, Options options = {});
        ~NativeStreams();
        NativeStreams(const NativeStreams&) = delete;
        NativeStreams& operator=(const NativeStreams&) = delete;

        [[nodiscard]] const Options& options() const { return m_opt; }
        [[nodiscard]] const disk::Store& store() const { return m_store; }
        void setThresholdBytes(size_t bytes) { m_opt.thresholdBytes = bytes; }
        // The decision (section 2.1): a sample streams when its engine copy is over the threshold, or when the pool would refuse it. 0 = never.
        [[nodiscard]] bool wants(uint64_t frames, bool poolWouldRefuse = false) const { return m_opt.thresholdBytes != 0 && (frames * 2 > m_opt.thresholdBytes || poolWouldRefuse); }

        // Registers `pcm` (mono int16 at `rate`) as the streamed sample `key`. A key that already streams is kept as it is (content-addressed). False with `error` on a full disk,
        // a rate or length the pool refuses, or no memory for the rings; the caller then falls back to the pool.
        bool put(uint64_t key, uint32_t rate, const int16_t* pcm, uint32_t frames, std::string& error);
        // The same from the FLAC of a state / a collected folder: a cache file that is already there is used without decoding.
        bool putFlac(uint64_t key, const uint8_t* flac, size_t size, std::string& error);
        [[nodiscard]] bool isStreamed(uint64_t key) const { return m_samples.count(key) != 0 && !m_samples.at(key).dropped; }
        [[nodiscard]] size_t count() const;
        bool drop(uint64_t key);                              // the pool entry goes; the stream closes a moment later (plans that name it retire first)
        void clear();                                         // every streamed sample (reset-project)
        void reap();                                          // closes the streams dropped more than 3 s ago; call from the host's garbage sweep
        // Brings a streamed sample back whole into the pool (false: it does not fit the pool's budget, it stays streamed).
        bool promote(uint64_t key);
        // Before buildMultiPlan: returns the words to build the plan from. A loop zone of a streamed sample gets the derived stream of the plan's baked copy (its own key: a loop of at
        // least two heads streams the copy, a shorter one is held whole in the pool up to the loop end); with `all` (WAVE tables, granular sources) every streamed sample the plan reads
        // comes back whole into the pool instead.
        [[nodiscard]] std::vector<int32_t> preparePlan(const int32_t* words, size_t count, bool all = false);

        // ---- MD SAMPLE slots (section 16): the packed words of a slot stream as half-word frames (fnaMdStream.h units) ----
        // Writes the cache file (key = a hash of the words and what the bank needs), opens the stream and returns it; the host builds its asset from it. id < 0 with `error` on failure.
        MdStreamed putMd(uint32_t slot, const uint32_t* words, size_t count, int64_t length, int64_t loop, int32_t rateScale, std::string& error);
        // The same from an embedded FLAC (a state): a warm cache file is used without decoding.
        MdStreamed putMdFlac(uint64_t key, uint32_t slot, int64_t length, int64_t loop, int32_t rateScale, const uint8_t* flac, size_t size, std::string& error);
        bool dropMd(uint32_t slot);
        [[nodiscard]] bool isMdStreamed(uint32_t slot) const;
        [[nodiscard]] int32_t mdStreamId(uint32_t slot) const;
        [[nodiscard]] uint64_t mdStreamKey(uint32_t slot) const;
        // The packed words of a streamed slot read back from its file (an export, a bundle).
        bool mdWords(uint64_t key, std::vector<uint32_t>& words) const;

        void refreshHeads(const EntryFn& entries, const MdEntryFn& mdEntries = {});

        // `only` (when given) limits it to those keys: the samples the project's plans read.
        [[nodiscard]] std::vector<Embedded> embedded(const std::vector<uint64_t>* only = nullptr) const;
        // Writes `<key>.flac` for every streamed sample into `folder`; returns the number written.
        size_t collect(const std::filesystem::path& folder, std::vector<std::string>* names = nullptr, const std::vector<uint64_t>* only = nullptr) const;

        // Message thread: the copy a render thread starts from. Null when nothing streams (the render then needs no gate).
        [[nodiscard]] std::shared_ptr<const OfflineSource> offlineSource(const EntryFn& entries, const MdEntryFn& mdEntries = {}) const;
        // Any thread: configures `render`'s own Streams, mirrors the streamed samples under the same ids (the plans of the project name them) and loads every head.
        [[nodiscard]] static std::unique_ptr<Offline> beginOffline(const OfflineSource& source, Session& render);
        [[nodiscard]] std::unique_ptr<Offline> beginOffline(Session& render, const EntryFn& entries, const MdEntryFn& mdEntries = {}) const
        {
            const auto source = offlineSource(entries, mdEntries);
            return source ? beginOffline(*source, render) : nullptr;
        }

        [[nodiscard]] Report report() const;
        [[nodiscard]] disk::Client* client() { return m_client.get(); }
        [[nodiscard]] size_t headsOf(uint64_t key) const;

        // An "<N> underruns ... " line for the diagnostics (Settings > About), nothing else surfaces it.
        [[nodiscard]] std::string diagnosticsLine() const;

    private:
        struct Sample
        {
            int32_t id = -1; uint32_t rate = 44100; uint64_t frames = 0;
            std::shared_ptr<disk::File> file;
            std::vector<EntryPoint> heads;
            // a derived loop copy (sourceKey = the sample it came from) and an MD slot (mdSlot > 0)
            uint64_t sourceKey = 0; uint32_t mdSlot = 0; int64_t mdLength = 0, mdLoop = -1; int32_t rateScale = 0; uint32_t loopStart = 0, loopEnd = 0;
            bool dropped = false; std::chrono::steady_clock::time_point since;
        };
        mutable uint64_t m_lastBytes = 0; mutable std::chrono::steady_clock::time_point m_lastStamp{};
        bool ensureConfigured(std::string& error);
        bool open(uint64_t key, std::string& error);
        uint64_t deriveLoop(uint64_t sourceKey, uint32_t loopStart, uint32_t loopEnd, uint32_t xfade);
        bool openMd(uint64_t key, uint32_t slot, int64_t length, int64_t loop, int32_t rateScale, std::string& error);
        void attach();
        void closeSample(Sample& s);

        Session& m_session;
        SamplePool& m_pool;
        Options m_opt;
        disk::Store m_store;
        std::shared_ptr<disk::Client> m_client;
        std::shared_ptr<disk::Service> m_service;
        bool m_configured = false, m_attached = false;
        std::unordered_map<uint64_t, Sample> m_samples;
    };
}
