#include "fnaStreamDisk.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <system_error>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <unistd.h>
#  include <sys/types.h>
#endif

namespace fs = std::filesystem;

namespace fna::stream::disk
{
    namespace
    {
        void put32(uint8_t* p, uint32_t v) { for(int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
        void put64(uint8_t* p, uint64_t v) { for(int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i)); }
        uint32_t get32(const uint8_t* p) { uint32_t v = 0; for(int i = 3; i >= 0; --i) v = (v << 8) | p[i]; return v; }
        uint64_t get64(const uint8_t* p) { uint64_t v = 0; for(int i = 7; i >= 0; --i) v = (v << 8) | p[i]; return v; }

        void encodeHeader(const FileInfo& info, uint8_t* page)
        {
            std::memset(page, 0, dataOffset);
            std::memcpy(page, "FNAS", 4);
            put32(page + 4, fileVersion);
            put32(page + 8, uint32_t(info.unit));
            put32(page + 12, info.rate);
            put64(page + 16, info.frames);
            put32(page + 24, info.loopStart);
            put32(page + 28, info.loopEnd);
            put64(page + 32, info.key);
        }

        bool decodeHeader(const uint8_t* page, FileInfo& info)
        {
            if(std::memcmp(page, "FNAS", 4) != 0 || get32(page + 4) != fileVersion) return false;
            const uint32_t unit = get32(page + 8);
            if(unit > 1) return false;
            info.unit = Unit(unit);
            info.rate = get32(page + 12);
            info.frames = get64(page + 16);
            info.loopStart = get32(page + 24);
            info.loopEnd = get32(page + 28);
            info.key = get64(page + 32);
            return info.frames > 0 && info.frames < (uint64_t(1) << 32);
        }

        // Host-endian check: the file is little-endian; every supported target is.
        bool littleEndian() { const uint16_t one = 1; uint8_t b; std::memcpy(&b, &one, 1); return b == 1; }

        intptr_t openRead(const fs::path& path)
        {
#if defined(_WIN32)
            const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            return h == INVALID_HANDLE_VALUE ? intptr_t(-1) : reinterpret_cast<intptr_t>(h);
#else
            return intptr_t(::open(path.c_str(), O_RDONLY));
#endif
        }
        void closeHandle(const intptr_t h)
        {
            if(h < 0) return;
#if defined(_WIN32)
            CloseHandle(reinterpret_cast<HANDLE>(h));
#else
            ::close(int(h));
#endif
        }
        // Reads exactly `n` bytes at `offset`; bytes past the end of the file are left as zeros. False on an error.
        bool preadAll(const intptr_t h, void* out, size_t n, uint64_t offset)
        {
            auto* p = static_cast<uint8_t*>(out);
            while(n)
            {
#if defined(_WIN32)
                OVERLAPPED ov{}; ov.Offset = DWORD(offset & 0xffffffffu); ov.OffsetHigh = DWORD(offset >> 32);
                DWORD got = 0;
                if(!ReadFile(reinterpret_cast<HANDLE>(h), p, DWORD(std::min<size_t>(n, 1u << 30)), &got, &ov)) { if(GetLastError() == ERROR_HANDLE_EOF) { std::memset(p, 0, n); return true; } return false; }
                const long long r = got;
#else
                const long long r = ::pread(int(h), p, n, off_t(offset));
                if(r < 0) { if(errno == EINTR) continue; return false; }
#endif
                if(r == 0) { std::memset(p, 0, n); return true; }
                p += r; n -= size_t(r); offset += uint64_t(r);
            }
            return true;
        }
    }

    // ---- File --------------------------------------------------------------------------------------------------------------------------------------------------
    File::~File() { closeHandle(m_handle); }

    std::shared_ptr<File> File::open(const fs::path& path, std::string& error)
    {
        if(!littleEndian()) { error = "big-endian host"; return nullptr; }
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if(ec) { error = "no such file"; return nullptr; }
        const intptr_t h = openRead(path);
        if(h < 0) { error = "cannot open"; return nullptr; }
        uint8_t page[headerBytes];
        FileInfo info;
        if(size < dataOffset || !preadAll(h, page, headerBytes, 0) || !decodeHeader(page, info) || size != dataOffset + info.frames * 2) { closeHandle(h); error = "not a complete stream file"; return nullptr; }
        std::shared_ptr<File> f(new File());
        f->m_info = info; f->m_path = path; f->m_handle = h;
        return f;
    }

    bool File::read(const uint64_t first, const uint32_t count, int16_t* const out) const
    {
        if(m_handle < 0 || !out) return false;
        if(first >= m_info.frames) { std::memset(out, 0, size_t(count) * 2); return true; }
        const uint64_t have = std::min<uint64_t>(count, m_info.frames - first);
        if(!preadAll(m_handle, out, size_t(have) * 2, dataOffset + first * 2)) return false;
        if(have < count) std::memset(out + have, 0, size_t(count - have) * 2);
        return true;
    }

    // ---- Store -------------------------------------------------------------------------------------------------------------------------------------------------
    fs::path Store::defaultRoot()
    {
        if(const char* env = std::getenv("FNA_CACHE_DIR"); env && *env) return fs::path(env);
#if defined(_WIN32)
        if(const char* base = std::getenv("LOCALAPPDATA"); base && *base) return fs::path(base) / "Native Groovebox" / "Cache";
        return fs::temp_directory_path() / "Native Groovebox" / "Cache";
#elif defined(__APPLE__)
        if(const char* home = std::getenv("HOME"); home && *home) return fs::path(home) / "Library" / "Caches" / "Native Groovebox";
        return fs::temp_directory_path() / "Native Groovebox";
#else
        if(const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) return fs::path(xdg) / "native-groovebox";
        if(const char* home = std::getenv("HOME"); home && *home) return fs::path(home) / ".cache" / "native-groovebox";
        return fs::temp_directory_path() / "native-groovebox";
#endif
    }

    Store::Store(fs::path root) : m_root(std::move(root)) {}

    std::string Store::keyText(const uint64_t key)
    {
        char b[20];
        std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(key));
        return b;
    }

    fs::path Store::fnasPath(const uint64_t key) const { return m_root / "stream" / (keyText(key) + ".fnas"); }

    bool Store::has(const uint64_t key, FileInfo* info) const
    {
        std::string error;
        const auto f = File::open(fnasPath(key), error);
        if(!f || f->info().key != key) return false;
        if(info) *info = f->info();
        std::error_code ec;
        fs::last_write_time(f->path(), fs::file_time_type::clock::now(), ec);   // used just now: the LRU stamp
        return true;
    }

    std::shared_ptr<File> Store::open(const uint64_t key, std::string& error) const
    {
        auto f = File::open(fnasPath(key), error);
        if(!f) return nullptr;
        if(f->info().key != key) { error = "file of another sample"; return nullptr; }
        std::error_code ec;
        fs::last_write_time(f->path(), fs::file_time_type::clock::now(), ec);
        return f;
    }

    bool Store::write(const FileInfo& infoIn, const int16_t* const frames, std::string& error) const
    {
        if(!frames || infoIn.frames == 0 || infoIn.frames >= (uint64_t(1) << 32)) { error = "empty sample"; return false; }
        if(!littleEndian()) { error = "big-endian host"; return false; }
        FileInfo info = infoIn;
        std::error_code ec;
        const fs::path target = fnasPath(info.key);
        fs::create_directories(target.parent_path(), ec);
        if(ec) { error = "cannot create the cache folder: " + ec.message(); return false; }
        const fs::path temp = target.parent_path() / (keyText(info.key) + ".tmp" + std::to_string(reinterpret_cast<uintptr_t>(&info) & 0xffff));
        std::FILE* f = std::fopen(temp.string().c_str(), "wb");
        if(!f) { error = "cannot write the cache file"; return false; }
        uint8_t page[dataOffset];
        encodeHeader(info, page);
        bool ok = std::fwrite(page, 1, dataOffset, f) == dataOffset;
        const size_t chunk = size_t(1) << 20;
        for(uint64_t done = 0; ok && done < info.frames;)
        {
            const size_t n = size_t(std::min<uint64_t>(chunk, info.frames - done));
            ok = std::fwrite(frames + done, 2, n, f) == n;
            done += n;
        }
        ok = std::fflush(f) == 0 && ok;
        ok = std::fclose(f) == 0 && ok;
        if(!ok) { fs::remove(temp, ec); error = "the cache file could not be written (disk full?)"; return false; }
        fs::rename(temp, target, ec);
        if(ec) { fs::remove(target, ec); ec.clear(); fs::rename(temp, target, ec); }
        if(ec) { fs::remove(temp, ec); error = "the cache file could not be moved into place"; return false; }
        return true;
    }

    uint64_t Store::sizeBytes() const
    {
        std::error_code ec;
        uint64_t total = 0;
        for(fs::directory_iterator it(m_root / "stream", ec), end; !ec && it != end; it.increment(ec))
            if(it->path().extension() == ".fnas") { std::error_code e2; total += it->file_size(e2); }
        return total;
    }

    uint64_t Store::evict(const uint64_t capBytes, const std::vector<uint64_t>& protectedKeys) const
    {
        struct Entry { fs::path path; uint64_t size; fs::file_time_type stamp; uint64_t key; };
        std::vector<Entry> files;
        std::error_code ec;
        uint64_t total = 0;
        for(fs::directory_iterator it(m_root / "stream", ec), end; !ec && it != end; it.increment(ec))
        {
            if(it->path().extension() != ".fnas") continue;
            std::error_code e2;
            const uint64_t size = it->file_size(e2);
            if(e2) continue;
            const auto stamp = it->last_write_time(e2);
            uint64_t key = 0;
            try { key = std::stoull(it->path().stem().string(), nullptr, 16); } catch(...) { key = 0; }
            files.push_back({it->path(), size, stamp, key});
            total += size;
        }
        std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.stamp < b.stamp; });
        uint64_t freed = 0;
        for(const auto& e : files)
        {
            if(total <= capBytes) break;
            if(std::find(protectedKeys.begin(), protectedKeys.end(), e.key) != protectedKeys.end()) continue;
            std::error_code e2;
            if(fs::remove(e.path, e2)) { total -= e.size; freed += e.size; }
        }
        return freed;
    }

    // ---- Client ------------------------------------------------------------------------------------------------------------------------------------------------
    Client::Client(Streams& streams) : m_streams(streams) {}
    Client::~Client() = default;

    void Client::bind(const uint32_t id, std::shared_ptr<File> file)
    {
        std::lock_guard<std::mutex> lock(m_filesLock);
        if(m_files.size() <= id) m_files.resize(size_t(id) + 1);
        const bool had = m_files[id] != nullptr;
        m_files[id] = std::move(file);
        if(!had && m_files[id]) m_bound.fetch_add(1);
        else if(had && !m_files[id]) m_bound.fetch_sub(1);
    }

    void Client::unbind(const uint32_t id)
    {
        std::lock_guard<std::mutex> lock(m_filesLock);
        if(id < m_files.size() && m_files[id]) { m_files[id] = nullptr; m_bound.fetch_sub(1); }
    }

    std::shared_ptr<File> Client::file(const uint32_t id) const
    {
        std::lock_guard<std::mutex> lock(m_filesLock);
        return id < m_files.size() ? m_files[id] : nullptr;
    }

    bool Client::read(const uint32_t stream, const uint32_t first, const uint32_t count, int16_t* const out)
    {
        const auto f = file(stream);
        if(!f) return false;
        if(const uint32_t d = m_delayMicros.load(std::memory_order_relaxed)) std::this_thread::sleep_for(std::chrono::microseconds(d));
        const bool ok = f->read(first, count, out);
        m_reads.fetch_add(1, std::memory_order_relaxed);
        m_bytes.fetch_add(uint64_t(count) * 2, std::memory_order_relaxed);
        return ok;
    }

    bool Client::serveOne(const Request& q, std::vector<int16_t>& scratch)
    {
        scratch.assign(q.count, 0);
        const uint32_t from = q.dir() == Dir::Reverse ? q.first - q.count + 1 : q.first;
        if(!read(q.stream, from, q.count, scratch.data())) std::fill(scratch.begin(), scratch.end(), int16_t(0));   // unreadable: silence, never a hang
        else if(q.dir() == Dir::Reverse) std::reverse(scratch.begin(), scratch.end());
        m_streams.fill(q.ring, q.generation, q.play, q.count, scratch.data());
        return true;
    }

    size_t Client::serveSome(std::vector<int16_t>& scratch, const size_t maxBatch)
    {
        m_users.fetch_add(1);
        struct Leave { std::atomic<int>& u; ~Leave() { u.fetch_sub(1); } } leave{m_users};
        if(m_closed.load()) return 0;
        Request batch[64];
        size_t n = 0;
        {
            std::unique_lock<std::mutex> lock(m_popLock, std::try_to_lock);
            if(!lock.owns_lock()) return 0;
            while(n < std::min<size_t>(maxBatch, 64) && m_streams.popRequest(batch[n])) ++n;
        }
        std::stable_sort(batch, batch + n, [](const Request& a, const Request& b) { return a.priority() < b.priority(); });   // 1 urgent before 2 normal
        for(size_t i = 0; i < n; ++i) serveOne(batch[i], scratch);
        return n;
    }

    size_t Client::pumpAll()
    {
        std::vector<int16_t> scratch;
        size_t total = 0;
        for(;;)
        {
            Request q;
            {
                std::lock_guard<std::mutex> lock(m_popLock);
                if(!m_streams.popRequest(q)) break;
            }
            serveOne(q, scratch);
            ++total;
        }
        return total;
    }

    // ---- Service -----------------------------------------------------------------------------------------------------------------------------------------------
    namespace
    {
        std::mutex g_serviceLock;
        std::weak_ptr<Service> g_service;
    }

    std::shared_ptr<Service> Service::acquire()
    {
        std::lock_guard<std::mutex> lock(g_serviceLock);
        if(auto s = g_service.lock()) return s;
        std::shared_ptr<Service> s(new Service());
        g_service = s;
        return s;
    }

    Service::~Service()
    {
        m_stop.store(true);
        for(auto& t : m_threads) if(t.joinable()) t.join();
    }

    void Service::setReadThreads(const size_t n) { std::lock_guard<std::mutex> lock(m_lock); if(m_threads.empty()) m_wanted = std::clamp<size_t>(n, 1, 8); }

    size_t Service::clients() const { std::lock_guard<std::mutex> lock(m_lock); return m_clients.size(); }

    void Service::startLocked()
    {
        if(!m_threads.empty()) return;
        m_stop.store(false);
        m_threadCount = m_wanted;
        for(size_t i = 0; i < m_threadCount; ++i) m_threads.emplace_back([this] { run(); });
    }

    void Service::attach(const std::shared_ptr<Client>& client)
    {
        std::lock_guard<std::mutex> lock(m_lock);
        if(std::find(m_clients.begin(), m_clients.end(), client) == m_clients.end()) m_clients.push_back(client);
        m_version.fetch_add(1);
        startLocked();
    }

    void Service::detach(const std::shared_ptr<Client>& client)
    {
        client->m_closed.store(true);
        {
            std::lock_guard<std::mutex> lock(m_lock);
            m_clients.erase(std::remove(m_clients.begin(), m_clients.end(), client), m_clients.end());
            m_version.fetch_add(1);
        }
        while(client->m_users.load() != 0) std::this_thread::sleep_for(std::chrono::microseconds(200));
    }

    void Service::run()
    {
        std::vector<std::shared_ptr<Client>> mine;
        uint64_t seen = 0;
        std::vector<int16_t> scratch;
        scratch.reserve(32768);
        uint32_t idle = 0;
        while(!m_stop.load(std::memory_order_relaxed))
        {
            if(const uint64_t v = m_version.load(); v != seen) { std::lock_guard<std::mutex> lock(m_lock); mine = m_clients; seen = m_version.load(); }
            bool worked = false, active = false;
            for(const auto& c : mine)
            {
                if(c->bound() == 0) continue;
                active = true;
                if(c->serveSome(scratch) > 0) worked = true;
            }
            if(worked) { idle = 0; continue; }
            // idle: 1 ms for a short while (a request waits at most that long), then 4 ms, and 25 ms when no client has a file at all
            ++idle;
            std::this_thread::sleep_for(std::chrono::microseconds(!active ? 25000 : idle < 400 ? 1000 : 4000));
        }
    }
}
