#pragma once

// Sample disk streaming, native disk side (docs/STREAMING.md section 3, milestone S7). Host-neutral C++17, no JUCE and no platform UI: the CLAP and the JUCE hosts both use it.
//
//   File      one `stream/<key>.fnas` (fna.stream/1): a 64-byte header in a 4,096-byte page, then little-endian int16 frames. Reads are `pread` (ReadFile with an offset on Windows),
//             never mmap: a page fault in the audio callback would be file I/O in the callback.
//   Store     the per-user content-addressed cache directory: atomic writes (temp file + rename, so a file is complete or absent), a check that a file is whole, least-recently-used
//             eviction above a byte cap. The FLAC sources are not touched.
//   Client    the disk side of one fna::stream::Streams: maps stream ids to files, answers request records (the SourceReader of heads and offline renders), serves them in priority order.
//   Service   one process-wide set of read threads shared by every plug-in instance and the Standalone (2 threads, normal priority, never real-time). It starts with the first
//             client that has a file and ends with the last; a project without streaming costs no thread.
//
// Threads: the audio thread never calls into this file (it only fills the Streams request queue). Client::bind / unbind and Store run on the message thread; the Service threads
// pop requests and call Streams::fill, which any thread may call.

#include "fnaStream.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fna::stream::disk
{
    constexpr uint32_t headerBytes = 64, dataOffset = 4096, fileVersion = 1;
    enum class Unit : uint32_t { Int16Mono = 0, MdHalfWords = 1 };

    // What an .fnas file says about itself (the header). `key` is the sample's 64-bit pool key (the first 16 hex digits of its content hash).
    struct FileInfo
    {
        Unit unit = Unit::Int16Mono;
        uint32_t rate = 44100;
        uint64_t frames = 0;
        uint32_t loopStart = 0, loopEnd = 0;
        uint64_t key = 0;
    };

    class File
    {
    public:
        ~File();
        // Opens and validates (magic, version, size = page + frames x 2). Null with `error` set otherwise.
        static std::shared_ptr<File> open(const std::filesystem::path& path, std::string& error);
        // Frames [first, first + count) in file order; frames past the end read as zeros. Thread safe (pread). False on an I/O error.
        bool read(uint64_t first, uint32_t count, int16_t* out) const;
        [[nodiscard]] const FileInfo& info() const { return m_info; }
        [[nodiscard]] const std::filesystem::path& path() const { return m_path; }
    private:
        File() = default;
        FileInfo m_info;
        std::filesystem::path m_path;
        intptr_t m_handle = -1;
    };

    class Store
    {
    public:
        // `root` is the cache directory (created on demand). The default is the per-user one of the OS (section 3.1); FNA_CACHE_DIR in the environment overrides it.
        explicit Store(std::filesystem::path root = defaultRoot());
        static std::filesystem::path defaultRoot();
        [[nodiscard]] const std::filesystem::path& root() const { return m_root; }
        [[nodiscard]] std::filesystem::path fnasPath(uint64_t key) const;
        static std::string keyText(uint64_t key);   // 16 lowercase hex digits
        // True when a complete, valid file for `key` exists (and marks it used).
        bool has(uint64_t key, FileInfo* info = nullptr) const;
        // Writes `frames` int16 frames as the file of `key`: to a temporary name, then renamed. An existing complete file is replaced. False with `error` on any failure (full disk).
        bool write(const FileInfo& info, const int16_t* frames, std::string& error) const;
        [[nodiscard]] std::shared_ptr<File> open(uint64_t key, std::string& error) const;
        // Deletes the least recently used .fnas files until the stream/ directory is at most `capBytes`; `protectedKeys` are never deleted (open streams). Returns bytes freed.
        uint64_t evict(uint64_t capBytes, const std::vector<uint64_t>& protectedKeys = {}) const;
        [[nodiscard]] uint64_t sizeBytes() const;
    private:
        std::filesystem::path m_root;
    };

    // The disk side of one Streams. Thread safe where noted.
    class Client final : public SourceReader
    {
    public:
        explicit Client(Streams& streams);
        ~Client() override;
        Client(const Client&) = delete;
        Client& operator=(const Client&) = delete;

        // message thread
        void bind(uint32_t streamId, std::shared_ptr<File> file);
        void unbind(uint32_t streamId);
        [[nodiscard]] size_t bound() const { return m_bound.load(std::memory_order_relaxed); }
        [[nodiscard]] std::shared_ptr<File> file(uint32_t streamId) const;
        // Test hook: every read waits this long first (a slowed disk). Microseconds; 0 = off.
        void setReadDelayMicros(uint32_t micros) { m_delayMicros.store(micros); }
        [[nodiscard]] uint64_t readsDone() const { return m_reads.load(); }
        [[nodiscard]] uint64_t bytesRead() const { return m_bytes.load(); }

        // SourceReader (any thread): heads and offline renders read through it. Reads the bound file of `stream`; an unbound stream is unreadable.
        bool read(uint32_t stream, uint32_t first, uint32_t count, int16_t* out) override;

        // Offline (an export on its own Streams, no Service attached): serve every queued request now on the calling thread. Returns the number served.
        size_t pumpAll();

        // Service threads: pop up to `maxBatch` requests (urgent first), read and fill them. Returns the number served. Several threads may call it at once.
        size_t serveSome(std::vector<int16_t>& scratch, size_t maxBatch = 16);

    private:
        friend class Service;
        Streams& m_streams;
        mutable std::mutex m_filesLock;
        std::vector<std::shared_ptr<File>> m_files;       // by stream id
        std::atomic<size_t> m_bound{0};
        std::mutex m_popLock;                              // one consumer of the request queue at a time
        std::atomic<int> m_users{0};
        std::atomic<bool> m_closed{false};
        std::atomic<uint32_t> m_delayMicros{0};
        std::atomic<uint64_t> m_reads{0}, m_bytes{0};
        bool serveOne(const Request& q, std::vector<int16_t>& scratch);
    };

    // The process-wide read threads. Shared: the first client creates it, the last one ends it.
    class Service
    {
    public:
        static std::shared_ptr<Service> acquire();
        ~Service();
        void attach(const std::shared_ptr<Client>& client);
        void detach(const std::shared_ptr<Client>& client);   // returns once no thread is inside the client
        [[nodiscard]] size_t clients() const;
        [[nodiscard]] size_t threads() const { return m_threadCount; }
        void setReadThreads(size_t n);                        // before the first attach (default 2)
    private:
        Service() = default;
        void run();
        void startLocked();
        mutable std::mutex m_lock;
        std::vector<std::shared_ptr<Client>> m_clients;
        std::atomic<uint64_t> m_version{1};
        std::vector<std::thread> m_threads;
        std::atomic<bool> m_stop{false};
        size_t m_threadCount = 2, m_wanted = 2;
    };
}
