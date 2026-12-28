#include "fnaStreamNative.h"

#include "fnaFlac.h"
#include "fnaMulti.h"
#include "fnaWaveTable.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fs = std::filesystem;

namespace fna::stream::native
{
    namespace
    {
        constexpr double offlineMaxIncrement = 16.0;   // the gate covers pitch up to four octaves; a faster voice would starve (counted)

        bool readAll(disk::File& f, std::vector<int16_t>& pcm)
        {
            pcm.assign(size_t(f.info().frames), 0);
            const size_t chunk = size_t(1) << 20;
            for(size_t done = 0; done < pcm.size(); done += chunk)
                if(!f.read(done, uint32_t(std::min(chunk, pcm.size() - done)), pcm.data() + done)) return false;
            return true;
        }
    }

    // ---- Offline -----------------------------------------------------------------------------------------------------------------------------------------------
    bool Offline::gate(const uint32_t blockFrames)
    {
        const uint32_t minAhead = 2u * (uint32_t(std::ceil(offlineMaxIncrement * double(blockFrames))) + 4u);
        bool waited = false;
        for(int spin = 0; spin < 100000; ++spin)
        {
            const size_t served = m_client->pumpAll();
            if(m_session->streamReady(minAhead)) { if(waited) ++m_waits; return true; }
            waited = true;
            if(served == 0) return false;   // nothing queued and still not ready: the disk cannot help
        }
        return false;
    }

    void Offline::waitHook(void* self) { static_cast<Offline*>(self)->m_client->pumpAll(); }

    Stats Offline::stats() const { return m_session->streams().stats(); }

    // ---- NativeStreams -----------------------------------------------------------------------------------------------------------------------------------------
    NativeStreams::NativeStreams(Session& session, SamplePool& pool, Options options)
        : m_session(session), m_pool(pool), m_opt(std::move(options)),
          m_store(m_opt.cacheDir.empty() ? disk::Store::defaultRoot() : m_opt.cacheDir),
          m_client(std::make_shared<disk::Client>(session.streams()))
    {
    }

    NativeStreams::~NativeStreams()
    {
        if(m_attached && m_service) m_service->detach(m_client);
        for(auto& [key, s] : m_samples) if(s.id >= 0) { m_client->unbind(uint32_t(s.id)); m_session.streams().close(uint32_t(s.id)); }
        m_session.streams().collect();
    }

    void NativeStreams::attach()
    {
        if(m_attached || !m_opt.useService) return;
        m_service = disk::Service::acquire();
        m_service->setReadThreads(m_opt.readThreads);
        m_service->attach(m_client);
        m_attached = true;
    }

    bool NativeStreams::ensureConfigured(std::string& error)
    {
        if(m_configured) return true;
        if(!m_session.streamConfigure(m_opt.config)) { error = "no memory for the streaming rings"; return false; }
        m_session.setStreamThreshold(m_opt.thresholdBytes);
        m_configured = true;
        return true;
    }

    size_t NativeStreams::count() const
    {
        size_t n = 0;
        for(const auto& [k, s] : m_samples) if(!s.dropped) ++n;
        return n;
    }

    bool NativeStreams::open(const uint64_t key, std::string& error)
    {
        std::string why;
        auto file = m_store.open(key, why);
        if(!file) { error = why; return false; }
        const auto& info = file->info();
        int16_t first = 0;
        file->read(0, 1, &first);
        const int32_t id = m_session.streams().open(uint32_t(info.frames));
        if(id < 0) { error = "no stream slot"; return false; }
        if(!m_pool.putStreamed(key, info.rate, uint32_t(id), uint32_t(info.frames), 0, 0, first, 0))
        {
            m_session.streams().close(uint32_t(id)); m_session.streams().collect();
            error = "the pool refused the streamed sample";
            return false;
        }
        Sample s;
        s.id = id; s.rate = info.rate; s.frames = info.frames; s.file = file;
        m_client->bind(uint32_t(id), file);
        m_samples[key] = std::move(s);
        attach();
        return true;
    }

    bool NativeStreams::put(const uint64_t key, const uint32_t rate, const int16_t* const pcm, const uint32_t frames, std::string& error)
    {
        if(!pcm || frames < 2 || rate < 8000 || rate > 192000) { error = "not a sample"; return false; }
        if(!ensureConfigured(error)) return false;
        const auto it = m_samples.find(key);
        if(it != m_samples.end())
        {
            Sample& s = it->second;
            if(s.frames == frames && s.rate == rate)
            {
                if(s.dropped)   // the same sample again (a project reload): the stream is still open, point the pool at it
                {
                    int16_t first = 0; s.file->read(0, 1, &first);
                    if(!m_pool.putStreamed(key, s.rate, uint32_t(s.id), uint32_t(s.frames), 0, 0, first, 0)) { error = "the pool refused the streamed sample"; return false; }
                    s.dropped = false;
                }
                else if(const auto b = m_pool.get(key); !b || !b->streamed)
                {
                    int16_t first = 0; s.file->read(0, 1, &first);
                    if(!m_pool.putStreamed(key, s.rate, uint32_t(s.id), uint32_t(s.frames), 0, 0, first, 0)) { error = "the pool refused the streamed sample"; return false; }
                }
                return true;
            }
            closeSample(s);
            m_samples.erase(it);
        }
        disk::FileInfo have;
        if(!m_store.has(key, &have) || have.frames != frames || have.rate != rate || have.unit != disk::Unit::Int16Mono)
        {
            disk::FileInfo info;
            info.unit = disk::Unit::Int16Mono; info.rate = rate; info.frames = frames; info.key = key;
            if(!m_store.write(info, pcm, error)) return false;
            m_store.evict(m_opt.cacheCapBytes, [&] { std::vector<uint64_t> keep; for(const auto& [k, s] : m_samples) keep.push_back(k); keep.push_back(key); return keep; }());
        }
        return open(key, error);
    }

    bool NativeStreams::putFlac(const uint64_t key, const uint8_t* const flac, const size_t size, std::string& error)
    {
        uint32_t rate = 0; uint64_t frames = 0;
        if(!fna::flac::info(flac, size, rate, frames) || frames < 2 || frames >= (uint64_t(1) << 32)) { error = "the embedded sample is not readable"; return false; }
        disk::FileInfo have;
        if(m_store.has(key, &have) && have.frames == frames && have.rate == rate)
        {
            // the cache of this machine already holds it: no decoding, only registration
            if(!ensureConfigured(error)) return false;
            if(const auto it = m_samples.find(key); it != m_samples.end() && !it->second.dropped) return true;
            if(const auto it = m_samples.find(key); it != m_samples.end()) { closeSample(it->second); m_samples.erase(it); }
            return open(key, error);
        }
        std::vector<int16_t> pcm;
        if(!fna::flac::decode(flac, size, pcm, rate) || pcm.size() != frames) { error = "the embedded sample could not be decoded"; return false; }
        return put(key, rate, pcm.data(), uint32_t(pcm.size()), error);
    }

    void NativeStreams::closeSample(Sample& s)
    {
        if(s.id < 0) return;
        m_client->unbind(uint32_t(s.id));
        m_session.streams().close(uint32_t(s.id));
        m_session.streams().collect();
        s.id = -1;
    }

    bool NativeStreams::drop(const uint64_t key)
    {
        const auto it = m_samples.find(key);
        if(it == m_samples.end() || it->second.dropped) return false;
        it->second.dropped = true;
        it->second.since = std::chrono::steady_clock::now();
        if(const auto b = m_pool.get(key); b && b->streamed) m_pool.drop(key);
        return true;
    }

    void NativeStreams::clear()
    {
        std::vector<uint64_t> keys;
        for(const auto& [k, s] : m_samples) keys.push_back(k);
        for(const uint64_t k : keys) drop(k);
    }

    void NativeStreams::reap()
    {
        const auto now = std::chrono::steady_clock::now();
        for(auto it = m_samples.begin(); it != m_samples.end();)
        {
            if(it->second.dropped && now - it->second.since > std::chrono::seconds(3)) { closeSample(it->second); it = m_samples.erase(it); }
            else ++it;
        }
    }

    bool NativeStreams::promote(const uint64_t key)
    {
        const auto it = m_samples.find(key);
        if(it == m_samples.end() || it->second.dropped) return false;
        std::vector<int16_t> pcm;
        if(!readAll(*it->second.file, pcm)) return false;
        if(!m_pool.put(key, it->second.rate, uint32_t(pcm.size()), pcm.data(), 1)) return false;   // over the budget: it stays streamed
        it->second.dropped = true;
        it->second.since = std::chrono::steady_clock::now();
        return true;
    }

    namespace
    {
        uint64_t mix64(uint64_t h, const uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); h *= 0xff51afd7ed558ccdull; h ^= h >> 33; return h; }
    }

    // The derived stream of a looped zone: the plan's baked copy (exactly what buildMultiPlan makes: value / 32768 in float, the crossfade baked into the last `xfade` frames before the
    // loop end, x 32767 rounded half away from zero), up to the loop end, with the loop in its header. Its own key from the source key and the loop. 0 = not possible.
    uint64_t NativeStreams::deriveLoop(const uint64_t sourceKey, const uint32_t ls, const uint32_t le, const uint32_t xfade)
    {
        const auto src = m_samples.find(sourceKey);
        if(src == m_samples.end() || src->second.dropped || le > src->second.frames || le <= ls || le - ls < 64) return 0;
        uint64_t derived = mix64(mix64(mix64(sourceKey, ls), le), xfade);
        if(derived == sourceKey || derived == 0) derived ^= 1;
        if(const auto have = m_samples.find(derived); have != m_samples.end() && !have->second.dropped) return derived;
        const auto bufferHas = m_pool.get(derived);
        if(bufferHas && !bufferHas->streamed) return derived;   // a short loop already held whole
        std::vector<int16_t> pcm(le);
        if(!src->second.file->read(0, le, pcm.data())) return 0;
        if(le - ls < 2 * m_opt.config.headFrames)
        {
            // too short to stream (a loop under two heads): hold the sample up to the loop end whole; the plan bakes the loop from it
            return m_pool.put(derived, src->second.rate, le, pcm.data(), 1) ? derived : 0;
        }
        std::vector<float> x(le);
        for(uint32_t n = 0; n < le; ++n) x[n] = float(pcm[n]) * (1.0f / 32768.0f);
        prep::Loop loop; loop.ok = true; loop.start = ls; loop.end = le; loop.xfade = std::min<size_t>(xfade, ls);
        prep::bakeCrossfade(x, loop);
        std::vector<int16_t> baked(le);
        for(uint32_t n = 0; n < le; ++n) baked[n] = int16_t(std::lround(std::clamp(x[n], -1.0f, 1.0f) * 32767.0f));
        std::string error;
        disk::FileInfo have;
        if(!m_store.has(derived, &have) || have.frames != le || have.loopStart != ls || have.loopEnd != le)
        {
            disk::FileInfo info; info.unit = disk::Unit::Int16Mono; info.rate = src->second.rate; info.frames = le; info.loopStart = ls; info.loopEnd = le; info.key = derived;
            if(!m_store.write(info, baked.data(), error)) return 0;
        }
        auto file = m_store.open(derived, error);
        if(!file) return 0;
        const int32_t id = m_session.streams().open(le, ls, le);
        if(id < 0) return 0;   // a loop the core refuses
        if(!m_pool.putStreamed(derived, src->second.rate, uint32_t(id), le, ls, le, baked[0], ls > 0 ? baked[ls - 1] : int16_t(0)))
        {
            m_session.streams().close(uint32_t(id)); m_session.streams().collect();
            return 0;
        }
        Sample s;
        s.id = id; s.rate = src->second.rate; s.frames = le; s.file = file; s.sourceKey = sourceKey; s.loopStart = ls; s.loopEnd = le;
        m_client->bind(uint32_t(id), file);
        m_samples[derived] = std::move(s);
        attach();
        return derived;
    }

    std::vector<int32_t> NativeStreams::preparePlan(const int32_t* const words, const size_t count, const bool all)
    {
        std::vector<int32_t> out(words ? words : nullptr, words ? words + count : nullptr);
        if(!words || m_samples.empty()) return out;
        const auto keyOf = [](const int32_t lo, const int32_t hi) { return uint64_t(uint32_t(lo)) | (uint64_t(uint32_t(hi)) << 32); };
        if(count >= waveTableWords && words[0] == waveTableMagic) { promote(keyOf(words[8], words[9])); return out; }
        if(count < multiPlanHeaderWords || words[0] != multiPlanMagic || words[1] != 1) return out;
        const size_t zones = size_t(std::clamp<int32_t>(words[2], 0, int32_t(multiMaxZones)));
        if(count < multiPlanHeaderWords + zones * multiPlanZoneWords) return out;
        for(size_t i = 0; i < zones; ++i)
        {
            int32_t* w = out.data() + multiPlanHeaderWords + i * multiPlanZoneWords;
            const uint64_t key = keyOf(w[0], w[1]);
            if(!isStreamed(key)) continue;
            if(all) { promote(key); continue; }
            const bool looped = w[13] != 0 && w[11] > w[10] && w[10] >= 0 && w[11] - w[10] >= 64;
            if(!looped) continue;
            const uint32_t ls = uint32_t(w[10]), le = uint32_t(w[11]), xfade = uint32_t(std::clamp<int32_t>(w[12], 0, w[10]));
            if(const uint64_t derived = deriveLoop(key, ls, le, xfade); derived != 0) { w[0] = int32_t(derived & 0xffffffffu); w[1] = int32_t(derived >> 32); }
        }
        return out;
    }

    // ---- MD SAMPLE slots ---------------------------------------------------------------------------------------------------------------------------------------
    bool NativeStreams::openMd(const uint64_t key, const uint32_t slot, const int64_t length, const int64_t loop, const int32_t rateScale, std::string& error)
    {
        auto file = m_store.open(key, error);
        if(!file) return false;
        const int32_t id = m_session.streams().open(uint32_t(file->info().frames));
        if(id < 0) { error = "no stream slot"; return false; }
        Sample s;
        s.id = id; s.rate = file->info().rate; s.frames = file->info().frames; s.file = file; s.mdSlot = slot; s.mdLength = length; s.mdLoop = loop; s.rateScale = rateScale;
        m_client->bind(uint32_t(id), file);
        m_samples[key] = std::move(s);
        attach();
        return true;
    }

    MdStreamed NativeStreams::putMd(const uint32_t slot, const uint32_t* const words, const size_t count, const int64_t length, const int64_t loop, const int32_t rateScale, std::string& error)
    {
        MdStreamed out;
        if(!words || count == 0 || count * 2 >= (size_t(1) << 32) || length <= 0 || length > int64_t(count) * 2) { error = "not a sample"; return out; }
        if(!ensureConfigured(error)) return out;
        dropMd(slot);   // the slot's old stream goes (deferred)
        std::vector<int16_t> frames(count * 2);
        uint64_t h = mix64(mix64(mix64(0x4d44ull, uint64_t(length)), uint64_t(loop + 1)), uint64_t(rateScale));
        for(size_t i = 0; i < count; ++i)
        {
            frames[2 * i] = int16_t(uint16_t(words[i] & 0xffffu));
            frames[2 * i + 1] = int16_t((words[i] >> 16) & 0xffu);
            h = (h ^ words[i]) * 1099511628211ull;
        }
        const uint64_t key = h | 1;   // never 0
        if(const auto it = m_samples.find(key); it != m_samples.end() && it->second.dropped) { closeSample(it->second); m_samples.erase(it); }
        disk::FileInfo have;
        if(!m_store.has(key, &have) || have.frames != frames.size() || have.unit != disk::Unit::MdHalfWords)
        {
            disk::FileInfo info; info.unit = disk::Unit::MdHalfWords; info.rate = uint32_t(rateScale); info.frames = frames.size(); info.key = key;
            if(!m_store.write(info, frames.data(), error)) return out;
            m_store.evict(m_opt.cacheCapBytes, [&] { std::vector<uint64_t> keep; for(const auto& [k, s] : m_samples) keep.push_back(k); keep.push_back(key); return keep; }());
        }
        if(m_samples.count(key) == 0 && !openMd(key, slot, length, loop, rateScale, error)) return out;
        if(m_samples.count(key) != 0) { m_samples[key].mdSlot = slot; m_samples[key].mdLength = length; m_samples[key].mdLoop = loop; m_samples[key].rateScale = rateScale; }
        out.id = m_samples[key].id; out.words = int64_t(count); out.key = key;
        return out;
    }

    MdStreamed NativeStreams::putMdFlac(const uint64_t key, const uint32_t slot, const int64_t length, const int64_t loop, const int32_t rateScale, const uint8_t* const flac, const size_t size, std::string& error)
    {
        MdStreamed out;
        uint32_t rate = 0; uint64_t frames = 0;
        if(!fna::flac::info(flac, size, rate, frames) || frames < 2 || (frames & 1) || frames >= (uint64_t(1) << 32)) { error = "the embedded sample is not readable"; return out; }
        if(!ensureConfigured(error)) return out;
        dropMd(slot);
        disk::FileInfo have;
        if(!m_store.has(key, &have) || have.frames != frames || have.unit != disk::Unit::MdHalfWords)
        {
            std::vector<int16_t> pcm;
            if(!fna::flac::decode(flac, size, pcm, rate) || pcm.size() != frames) { error = "the embedded sample could not be decoded"; return out; }
            disk::FileInfo info; info.unit = disk::Unit::MdHalfWords; info.rate = uint32_t(rateScale); info.frames = frames; info.key = key;
            if(!m_store.write(info, pcm.data(), error)) return out;
        }
        if(const auto it = m_samples.find(key); it != m_samples.end()) { closeSample(it->second); m_samples.erase(it); }
        if(!openMd(key, slot, length, loop, rateScale, error)) return out;
        out.id = m_samples[key].id; out.words = int64_t(frames / 2); out.key = key;
        return out;
    }

    bool NativeStreams::dropMd(const uint32_t slot)
    {
        bool any = false;
        for(auto& [k, s] : m_samples)
            if(s.mdSlot == slot && s.mdSlot != 0 && !s.dropped) { s.dropped = true; s.since = std::chrono::steady_clock::now(); any = true; }
        return any;
    }

    bool NativeStreams::isMdStreamed(const uint32_t slot) const
    {
        for(const auto& [k, s] : m_samples) if(s.mdSlot == slot && slot != 0 && !s.dropped) return true;
        return false;
    }

    int32_t NativeStreams::mdStreamId(const uint32_t slot) const
    {
        for(const auto& [k, s] : m_samples) if(s.mdSlot == slot && slot != 0 && !s.dropped) return s.id;
        return -1;
    }

    uint64_t NativeStreams::mdStreamKey(const uint32_t slot) const
    {
        for(const auto& [k, s] : m_samples) if(s.mdSlot == slot && slot != 0 && !s.dropped) return k;
        return 0;
    }

    bool NativeStreams::mdWords(const uint64_t key, std::vector<uint32_t>& words) const
    {
        const auto it = m_samples.find(key);
        if(it == m_samples.end()) return false;
        std::vector<int16_t> frames;
        if(!readAll(*it->second.file, frames)) return false;
        words.resize(frames.size() / 2);
        for(size_t i = 0; i < words.size(); ++i) words[i] = uint32_t(uint16_t(frames[2 * i])) | ((uint32_t(uint16_t(frames[2 * i + 1])) & 0xffu) << 16);
        return true;
    }

    void NativeStreams::refreshHeads(const EntryFn& entries, const MdEntryFn& mdEntries)
    {
        if(m_samples.empty() || !m_configured) return;
        auto& streams = m_session.streams();
        bool changed = false;
        for(auto& [key, s] : m_samples)
        {
            if(s.dropped || s.id < 0) continue;
            std::vector<EntryPoint> wanted;
            if(s.mdSlot) { if(mdEntries) wanted = mdEntries(s.mdSlot, s.mdLength, s.mdLoop); }
            else if(entries) wanted = entries(key);
            if(std::find(wanted.begin(), wanted.end(), EntryPoint{0, false}) == wanted.end()) wanted.push_back({0, false});
            if(wanted.size() > 256) wanted.resize(256);
            for(const auto& e : wanted)
            {
                if(std::find(s.heads.begin(), s.heads.end(), e) != s.heads.end()) continue;
                if(e.entry >= s.frames) continue;
                if(streams.putHeadFrom(uint32_t(s.id), e.entry, e.reverse ? Dir::Reverse : Dir::Forward, *m_client)) { s.heads.push_back(e); changed = true; }
            }
            for(size_t i = 0; i < s.heads.size();)
            {
                if(std::find(wanted.begin(), wanted.end(), s.heads[i]) != wanted.end()) { ++i; continue; }
                streams.dropHead(uint32_t(s.id), s.heads[i].entry, s.heads[i].reverse ? Dir::Reverse : Dir::Forward);
                s.heads.erase(s.heads.begin() + long(i));
                changed = true;
            }
        }
        if(changed) streams.collect();
    }

    size_t NativeStreams::headsOf(const uint64_t key) const
    {
        const auto it = m_samples.find(key);
        return it == m_samples.end() ? 0 : it->second.heads.size();
    }

    std::vector<Embedded> NativeStreams::embedded(const std::vector<uint64_t>* const only) const
    {
        std::vector<Embedded> out;
        std::vector<uint64_t> keys;
        const auto wanted = [&](const uint64_t k) { return !only || std::find(only->begin(), only->end(), k) != only->end(); };
        for(const auto& [k, s] : m_samples)
        {
            if(s.dropped) continue;
            uint64_t effective = k;
            if(s.mdSlot) { keys.push_back(k); continue; }                          // an MD slot is always part of the project
            if(s.sourceKey)                                                          // a derived loop copy travels as its source
            {
                if(!wanted(k) && !wanted(s.sourceKey)) continue;
                effective = s.sourceKey;
            }
            else if(!wanted(k)) continue;
            keys.push_back(effective);
        }
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        for(const uint64_t key : keys)
        {
            const auto it = m_samples.find(key);
            if(it == m_samples.end() || it->second.dropped) continue;
            const Sample& s = it->second;
            std::vector<int16_t> pcm;
            if(!readAll(*s.file, pcm)) continue;
            Embedded e;
            e.key = key; e.rate = s.mdSlot ? 44100u : s.rate; e.frames = s.frames;
            if(s.mdSlot) { e.md = true; e.slot = s.mdSlot; e.length = s.mdLength; e.loop = s.mdLoop; e.rateScale = s.rateScale; }
            if(!fna::flac::encode(pcm.data(), pcm.size(), e.rate, e.flac)) continue;
            out.push_back(std::move(e));
        }
        return out;
    }

    size_t NativeStreams::collect(const fs::path& folder, std::vector<std::string>* names, const std::vector<uint64_t>* const only) const
    {
        std::error_code ec;
        fs::create_directories(folder, ec);
        if(ec) return 0;
        size_t written = 0;
        for(const auto& e : embedded(only))
        {
            const std::string name = disk::Store::keyText(e.key) + ".flac";
            std::FILE* f = std::fopen((folder / name).string().c_str(), "wb");
            if(!f) continue;
            const bool ok = std::fwrite(e.flac.data(), 1, e.flac.size(), f) == e.flac.size();
            if(std::fclose(f) == 0 && ok) { ++written; if(names) names->push_back(name); }
        }
        return written;
    }

    std::shared_ptr<const OfflineSource> NativeStreams::offlineSource(const EntryFn& entries, const MdEntryFn& mdEntries) const
    {
        auto source = std::make_shared<OfflineSource>();
        source->config = m_opt.config;
        for(const auto& [key, s] : m_samples)
        {
            if(s.id < 0) continue;
            OfflineSource::Sample o;
            o.key = key; o.id = s.id; o.frames = s.frames; o.file = s.file;
            if(!s.dropped)
            {
                if(s.mdSlot) { if(mdEntries) o.entries = mdEntries(s.mdSlot, s.mdLength, s.mdLoop); }
                else if(entries) o.entries = entries(key);
                if(std::find(o.entries.begin(), o.entries.end(), EntryPoint{0, false}) == o.entries.end()) o.entries.push_back({0, false});
            }
            source->samples.push_back(std::move(o));
        }
        if(source->samples.empty()) return nullptr;
        return source;
    }

    std::unique_ptr<Offline> NativeStreams::beginOffline(const OfflineSource& source, Session& render)
    {
        if(!render.streamConfigure(source.config)) return nullptr;
        auto out = std::make_unique<Offline>();
        out->m_session = &render;
        out->m_client = std::make_unique<disk::Client>(render.streams());
        render.setStreamOfflineWait(&Offline::waitHook, out.get());   // an MD run that is not resident waits for the disk here
        int32_t top = -1;
        for(const auto& s : source.samples) top = std::max(top, s.id);
        std::vector<uint32_t> dummies;
        for(int32_t id = 0; id <= top; ++id)
        {
            const OfflineSource::Sample* found = nullptr;
            for(const auto& s : source.samples) if(s.id == id) { found = &s; break; }
            const int32_t got = render.streams().open(found ? uint32_t(found->frames) : 2u);
            if(got != id) return nullptr;
            if(found) { out->m_client->bind(uint32_t(id), found->file); ++out->m_mirrored; }
            else dummies.push_back(uint32_t(id));
        }
        for(const uint32_t d : dummies) render.streams().close(d);
        render.streams().collect();
        for(const auto& s : source.samples)
            for(const auto& e : s.entries)
                if(e.entry < s.frames) render.streams().putHeadFrom(uint32_t(s.id), e.entry, e.reverse ? Dir::Reverse : Dir::Forward, *out->m_client);
        return out;
    }

    Report NativeStreams::report() const
    {
        Report r;
        r.stats = m_session.streams().stats();
        r.streams = count();
        for(const auto& [k, s] : m_samples) r.headsResident += s.heads.size();
        r.diskReads = m_client->readsDone(); r.diskBytes = m_client->bytesRead();
        r.cacheBytes = m_store.sizeBytes();
        r.memoryBytes = m_session.streamMemoryBytes();
        return r;
    }

    std::string NativeStreams::diagnosticsLine() const
    {
        const auto r = report();
        const auto now = std::chrono::steady_clock::now();
        double mibs = 0.0;
        if(m_lastStamp.time_since_epoch().count() != 0)
        {
            const double dt = std::chrono::duration<double>(now - m_lastStamp).count();
            if(dt > 0.05 && r.stats.bytesRead >= m_lastBytes) mibs = double(r.stats.bytesRead - m_lastBytes) / dt / (1024.0 * 1024.0);
        }
        m_lastStamp = now; m_lastBytes = r.stats.bytesRead;
        char b[200];
        std::snprintf(b, sizeof b, "Disk: %u underruns, %u cold starts, %u of %u streams, %.1f MiB/s", r.stats.underruns, r.stats.coldStarts, r.stats.ringsInUse, m_opt.config.rings, mibs);
        return b;
    }
}
