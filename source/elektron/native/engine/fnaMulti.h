#pragma once

// MULTI: the multi-sample machine of the instrument packs (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 3.1, machine id 108). Independently written FNA code:
// no MD/MM DSP and no compatibility claim. Header-only, like the other machines.
//
//   SamplePool   mono 16-bit PCM buffers by a 64-bit key (the first 16 hex digits of the sample hash), allocated and freed on the message thread only.
//   MultiPlan    one prepared instrument: zones (key range x velocity range, root, round robin, gain, loop points), a lookup table (128 keys x 8 velocity
//                bands) and the buffers the zones read. Built on the message thread (Session::loadInstrument) and handed to the engine as a raw pointer;
//                the audio callback only reads it (and bumps its round-robin counters). A plan is deleted after the engine has moved to its successor.
//   MultiCandidate  the voice: Hermite repitch from the nearest root, an optional sustain loop (the crossfade is baked into the plan's copy of the
//                buffer at load time), a decay envelope, a velocity law, round robin, start offset. 32-frame blocks at the engine's 44.1 kHz.
//
// Audio callback rules: the voice allocates nothing, takes no lock, parses nothing, reads no file. Stereo sources are mixed down to mono when they are
// put into the pool (the track chain behind the machine is mono until the pan stage, like every machine here).

#include "fnaInstrumentPrep.h"
#include "fnaSamplePool.h"
#include "fnaStream.h"
#include "fnaWaveTable.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace fna
{
    // ---- the plan ----------------------------------------------------------------------------------------------------------------------------------------
    // The numeric form that crosses the ABI and the host command (Int32 words). Header: magic, version, zone count, then per instrument words, then the zones.
    //   [0] magic 'MULT'   [1] version 1   [2] zone count   [3] decay knob 0..127 (127 holds)   [4] level knob 0..127   [5] gain in 1/100 dB (the instrument trim)
    //   [6] release ms     [7] reserved
    // zone (16 words): keyLo keyHi rateHz root*100+cents(+10000 offset not used: signed) lo hi vlo vhi rr gain*100 loopStart loopEnd loopXfade loopMode tier reserved
    // keyLo/keyHi are the two 32-bit halves of the pool key.
    constexpr int32_t multiPlanMagic = 0x4d554c54;
    constexpr size_t multiPlanHeaderWords = 8, multiPlanZoneWords = 16;
    constexpr size_t multiMaxZones = 512;

    struct MultiZone
    {
        const int16_t* data = nullptr;   // the zone's samples (the pool buffer, or the plan's own baked copy for a loop)
        uint32_t frames = 0;             // frames the voice may read; for a loop zone the loop end
        double step = 1.0;               // source rate / 44100
        double root = 60.0;              // semitones (root + cents / 100)
        uint8_t lo = 0, hi = 127, vlo = 1, vhi = 127, rr = 0;
        float gain = 1.0f;
        uint32_t loopStart = 0, loopEnd = 0;   // loopEnd 0 = no loop
        // Streaming (docs/STREAMING.md S2): a streamed zone has no `data`; `stream` is its fna::stream id (opened with frames, loopStart, loopEnd of this zone; a loop zone's stream
        // is the plan's baked copy). The two edge frames are what a Hermite neighbour outside the unrolled stream reads: file frame 0 and file frame loopStart - 1.
        bool streamed = false; uint32_t stream = 0; int16_t edgeFirst = 0, edgeLoopPre = 0;
    };

    class MultiPlan
    {
    public:
        static constexpr size_t bands = 8;
        std::vector<MultiZone> zones;
        uint8_t decayKnob = 80, levelKnob = 127; float gainDb = 0.0f; uint16_t releaseMs = 40;
        std::shared_ptr<const WaveTable> wave;   // a WAVE instrument (machine 109): no zones, the table instead
        [[nodiscard]] bool isWave() const { return wave != nullptr; }
        // Builds the lookup. Every key reaches at least one zone: a key outside every zone range falls back to the zones of the nearest root.
        void index()
        {
            m_list.clear();
            for(size_t k = 0; k < 128; ++k)
            {
                std::vector<uint16_t> hit;
                for(size_t z = 0; z < zones.size(); ++z) if(k >= zones[z].lo && k <= zones[z].hi) hit.push_back(uint16_t(z));
                if(hit.empty() && !zones.empty())
                {
                    double best = 1e9;
                    for(const auto& zone : zones) best = std::min(best, std::abs(zone.root - double(k)));
                    for(size_t z = 0; z < zones.size(); ++z) if(std::abs(zones[z].root - double(k)) <= best + 1e-9) hit.push_back(uint16_t(z));
                }
                for(size_t b = 0; b < bands; ++b)
                {
                    Cell& c = m_cell[k * bands + b];
                    c.first = uint32_t(m_list.size()); c.count = 0;
                    const int vmin = int(b) * 16 + 1, vmax = std::min(127, int(b) * 16 + 16);
                    for(const auto z : hit) if(zones[z].vlo <= vmax && zones[z].vhi >= vmin) { m_list.push_back(z); ++c.count; }
                    if(c.count == 0) for(const auto z : hit) { m_list.push_back(z); ++c.count; }   // no layer reaches this band: all of the key's zones compete
                }
            }
            resetRoundRobin();
        }
        void resetRoundRobin() { m_rr.fill(0); m_random = 0x9e3779b9u; }
        // The zone for a note: the candidates of the cell that hold the velocity, one round robin of them. mode 0 first, 1 cycle, 2 random. Audio-thread safe.
        [[nodiscard]] const MultiZone* pick(const int key, const int velocity, const int mode)
        {
            if(zones.empty()) return nullptr;
            const size_t k = size_t(std::clamp(key, 0, 127)), v = size_t(std::clamp(velocity, 1, 127)), cellIndex = k * bands + ((v - 1) >> 4);
            const Cell& c = m_cell[cellIndex];
            if(c.count == 0) return &zones[0];
            // the candidates whose velocity range holds v (else the nearest range); group by (vlo, vhi) of the first match; round robin over the group
            const MultiZone* chosen = nullptr; int bestDist = 1 << 20;
            for(uint32_t i = 0; i < c.count; ++i)
            {
                const MultiZone& z = zones[m_list[c.first + i]];
                const int d = int(v) < z.vlo ? z.vlo - int(v) : int(v) > z.vhi ? int(v) - z.vhi : 0;
                if(d < bestDist) { bestDist = d; chosen = &z; }
            }
            if(!chosen) return &zones[0];
            uint32_t group[16]; uint32_t n = 0;
            for(uint32_t i = 0; i < c.count && n < 16; ++i)
            {
                const uint16_t zi = m_list[c.first + i];
                if(zones[zi].vlo == chosen->vlo && zones[zi].vhi == chosen->vhi && zones[zi].lo == chosen->lo && zones[zi].hi == chosen->hi) group[n++] = zi;
            }
            if(n <= 1 || mode == 0) return n ? &zones[group[0]] : chosen;
            std::sort(group, group + n, [this](uint32_t a, uint32_t b) { return zones[a].rr < zones[b].rr; });
            uint32_t pickAt;
            if(mode == 1) { pickAt = m_rr[cellIndex] % n; m_rr[cellIndex] = uint8_t((pickAt + 1) % n); }
            else { m_random ^= m_random << 13; m_random ^= m_random >> 17; m_random ^= m_random << 5; pickAt = m_random % n; }
            return &zones[group[pickAt]];
        }
        [[nodiscard]] bool owns(const MultiZone* zone) const { return !zones.empty() && zone >= zones.data() && zone < zones.data() + zones.size(); }
        // What keeps the buffers alive (pool buffers and the plan's baked loop copies): only the message thread touches these.
        std::vector<std::shared_ptr<const PoolBuffer>> keep;
        std::vector<std::vector<int16_t>> baked;
    private:
        struct Cell { uint32_t first = 0; uint32_t count = 0; };
        std::array<Cell, 128 * bands> m_cell{};
        std::vector<uint16_t> m_list;
        std::array<uint8_t, 128 * bands> m_rr{};
        uint32_t m_random = 0x9e3779b9u;
    };

    // Builds a plan from the words above. Message thread. `pool` supplies the buffers by key; zones whose buffer is missing are left out (the count tells).
    // Loop zones get their own copy of the buffer with the crossfade baked in (fna::prep::bakeCrossfade) and end at the loop end. Returns null when no zone is left.
    inline std::unique_ptr<MultiPlan> buildMultiPlan(const SamplePool& pool, const int32_t* words, const size_t count, size_t* missing = nullptr)
    {
        if(missing) *missing = 0;
        if(words && count >= waveTableWords && words[0] == waveTableMagic)   // a wavetable: the same call, the other magic
        {
            auto table = buildWaveTable(pool, words, count, missing);
            if(!table) return nullptr;
            auto wp = std::make_unique<MultiPlan>();
            wp->wave = std::move(table);
            wp->decayKnob = uint8_t(std::clamp<int32_t>(words[3], 0, 127)); wp->levelKnob = uint8_t(std::clamp<int32_t>(words[4], 0, 127));
            wp->gainDb = float(std::clamp<int32_t>(words[5], -2400, 2400)) * 0.01f; wp->releaseMs = uint16_t(std::clamp<int32_t>(words[6], 0, 2000));
            return wp;
        }
        if(!words || count < multiPlanHeaderWords || words[0] != multiPlanMagic || words[1] != 1) return nullptr;
        const size_t zoneCount = size_t(std::clamp<int32_t>(words[2], 0, int32_t(multiMaxZones)));
        if(count < multiPlanHeaderWords + zoneCount * multiPlanZoneWords) return nullptr;
        auto plan = std::make_unique<MultiPlan>();
        plan->decayKnob = uint8_t(std::clamp<int32_t>(words[3], 0, 127)); plan->levelKnob = uint8_t(std::clamp<int32_t>(words[4], 0, 127));
        plan->gainDb = float(std::clamp<int32_t>(words[5], -2400, 2400)) * 0.01f; plan->releaseMs = uint16_t(std::clamp<int32_t>(words[6], 0, 2000));
        plan->baked.reserve(zoneCount);
        for(size_t i = 0; i < zoneCount; ++i)
        {
            const int32_t* w = words + multiPlanHeaderWords + i * multiPlanZoneWords;
            const uint64_t key = uint64_t(uint32_t(w[0])) | (uint64_t(uint32_t(w[1])) << 32);
            const auto buffer = pool.get(key);
            if(!buffer) { if(missing) ++*missing; continue; }
            MultiZone z;
            z.step = double(buffer->rate) / 44100.0;
            z.root = std::clamp(double(w[3]) / 100.0, -48.0, 200.0);   // semitones; a hostile plan cannot make the pitch ratio inf
            z.lo = uint8_t(std::clamp<int32_t>(w[4], 0, 127)); z.hi = uint8_t(std::clamp<int32_t>(w[5], 0, 127));
            z.vlo = uint8_t(std::clamp<int32_t>(w[6], 1, 127)); z.vhi = uint8_t(std::clamp<int32_t>(w[7], 1, 127));
            z.rr = uint8_t(std::clamp<int32_t>(w[8], 0, 15));
            z.gain = std::pow(10.0f, float(std::clamp<int32_t>(w[9], -2400, 2400)) * 0.01f / 20.0f);
            if(buffer->streamed)   // read through the streaming core: the loop is the stream's own, there is nothing to bake
            {
                z.streamed = true; z.stream = buffer->stream; z.frames = buffer->frames; z.loopStart = buffer->loopStart; z.loopEnd = buffer->loopEnd;
                z.edgeFirst = buffer->edgeFirst; z.edgeLoopPre = buffer->edgeLoopPre;
                plan->keep.push_back(buffer);
                plan->zones.push_back(z);
                continue;
            }
            z.data = buffer->pcm.data(); z.frames = uint32_t(buffer->pcm.size());
            const int32_t ls = w[10], le = w[11], lx = w[12], lm = w[13];
            if(lm != 0 && le > ls && ls >= 0 && size_t(le) <= buffer->pcm.size() && le - ls >= 64)
            {
                // a copy with the seam crossfade baked in: the loop plays [start, end) and wraps; the buffer ends at the loop end
                std::vector<float> x; x.resize(size_t(le));
                for(size_t n = 0; n < size_t(le); ++n) x[n] = float(buffer->pcm[n]) * (1.0f / 32768.0f);
                prep::Loop loop; loop.ok = true; loop.start = size_t(ls); loop.end = size_t(le); loop.xfade = size_t(std::clamp<int32_t>(lx, 0, ls));
                prep::bakeCrossfade(x, loop);
                std::vector<int16_t> copy; copy.resize(size_t(le));
                for(size_t n = 0; n < size_t(le); ++n) copy[n] = int16_t(std::lround(std::clamp(x[n], -1.0f, 1.0f) * 32767.0f));
                plan->baked.push_back(std::move(copy));
                z.data = plan->baked.back().data(); z.frames = uint32_t(le); z.loopStart = uint32_t(ls); z.loopEnd = uint32_t(le);
            }
            plan->keep.push_back(buffer);
            plan->zones.push_back(z);
        }
        if(plan->zones.empty()) return nullptr;
        plan->index();
        return plan;
    }

    // The knob values an instrument's recipe sets on its track (DEC, REL, LVL); the other five stay as the track had them (`base`).
    inline std::array<double, 8> multiPlanKnobs(const MultiPlan& plan, std::array<double, 8> base = {64, 80, 0, 127, 64, 127, 20, 127})
    {
        base[1] = plan.decayKnob; base[7] = plan.levelKnob;
        base[6] = std::clamp(std::floor(double(plan.releaseMs) / 50.0 * 127.0), 0.0, 127.0);
        return base;
    }

    // The knob values a wavetable's recipe sets on its track (DEC, LVL); the others stay as the track had them. PTCH DEC SCAN SENV ATK VEL FINE LVL.
    inline std::array<double, 8> wavePlanKnobs(const MultiPlan& plan, std::array<double, 8> base = {64, 80, 0, 64, 0, 127, 64, 127})
    {
        base[1] = plan.decayKnob; base[7] = plan.levelKnob;
        return base;
    }

    // ---- the voice ---------------------------------------------------------------------------------------------------------------------------------------
    class MultiCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;   // PTCH DEC STRT VEL RR LOOP REL LVL
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word); return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) { if(!validKnob(knobs[i])) return false; next.words[i] = uint16_t(uint32_t(knobs[i]) * 128); }
            out = next; return true;
        }
        // PTCH centre, DEC 80 (about 0.3 s; the plan's decay overrides at load), start 0, velocity full, round robin cycle, loop on, release 20, level full.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 80, 0, 127, 64, 127, 20, 127}; }
        static Raw defaultControls() { Raw r; fromKnobs(defaultKnobs(), r); return r; }

        bool prepare(const double sampleRate) { if(sampleRate != 44100.0) return false; m_prepared = true; init(); return true; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void init() { m_streams = nullptr; m_lease = stream::Lease{}; m_entry = 0; m_wrapped = 0; m_last = 0.0f; m_prevStarved = false; m_gate = false; m_env = 0.0f; m_pos = 0.0; m_zone = nullptr; }
        // The streams a streamed zone leases from (the engine sets it before every trigger; null = streamed zones are silent).
        void setStreams(stream::Streams* streams) { m_streams = streams; }
        // The entry point a trigger with start knob `startKnob` (0..127) leases on a streamed zone: one frame before the start frame (the Hermite window reads one frame behind).
        // The host loads a head here (core::streamEntryPoints, S4).
        static uint32_t streamEntry(const MultiZone& z, const double startKnob)
        {
            const double pos = (startKnob / 127.0) * double(z.frames > 8 ? z.frames - 8 : 0);
            const auto frame = uint32_t(pos);
            return frame > 0 ? frame - 1 : 0;
        }
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw; m_ratio = pitchRatio; return true;
        }

        // A note. `plan` may be null (the track has no instrument: the voice is silent). The key is 60 plus the semitones of the pitch ratio.
        void trigger(MultiPlan* plan, const float velocity)
        {
            releaseStream();
            m_gate = false;
            if(!m_prepared || !plan) return;
            const double semis = m_ratio == 1.0 ? 0.0 : 12.0 * std::log2(m_ratio);
            const int key = int(std::lround(60.0 + semis));
            const int vel = int(std::clamp(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f), 1l, 127l));
            const auto rrKnob = knob(4); const int mode = rrKnob < 43 ? 0 : rrKnob < 85 ? 1 : 2;
            const MultiZone* z = plan->pick(key, vel, mode);
            if(!z || (!z->data && !(z->streamed && m_streams)) || z->frames < 2) return;
            m_zone = z;
            const double tune = knob(0) - 64.0;   // one semitone per step of the knob (a PTCH lock plays a melody)
            const double pitch = 60.0 + semis + tune;
            m_increment = std::clamp(z->step * std::exp2(std::clamp((pitch - z->root) / 12.0, -16.0, 6.0)), 0.0, 64.0);   // bounded: the loop wrap below takes at most one fmod
            const double startFraction = knob(2) / 127.0;
            m_pos = startFraction * double(z->frames > 8 ? z->frames - 8 : 0);
            // velocity law: amount 0 = every note full, 127 = proportional to the note's velocity
            const double amount = knob(3) / 127.0;
            m_velGain = float(1.0 - amount + amount * double(vel) / 127.0);
            m_gain = z->gain * std::pow(10.0f, plan->gainDb / 20.0f) * float(knob(7) / 127.0);
            const double decayKnob = std::clamp(knob(1), 0.0, 127.0);
            const double seconds = decayKnob >= 126.5 ? 0.0 : 0.004 * std::pow(1500.0, decayKnob / 126.0);
            m_decay = seconds > 0.0 ? float(std::exp(-1.0 / (seconds * 44100.0))) : 1.0f;
            m_loop = z->loopEnd > z->loopStart && knob(5) >= 64.0;
            m_fadeFrames = std::max<uint32_t>(2, uint32_t(double(knob(6) / 127.0) * 0.05 * 44100.0));
            m_env = 1.0f; m_gate = true;
            if(z->streamed)
            {
                m_entry = streamEntry(*z, knob(2)); m_wrapped = 0; m_prevStarved = false; m_last = 0.0f;
                m_lease = m_streams->begin(z->stream, m_entry, stream::Dir::Forward);   // an invalid lease (no ring free) plays silence, counted by the host
            }
        }
        [[nodiscard]] bool sounding() const { return m_gate; }
        // True while this voice reads a zone of `plan` (a plan is deleted only when nothing does).
        [[nodiscard]] bool reads(const MultiPlan* plan) const { return m_gate && m_zone && plan && plan->owns(m_zone); }

        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            if(!m_gate || !m_zone) { out.fill(0.0f); return true; }
            const MultiZone& z = *m_zone;
            const double inc = m_increment;
            const int16_t* span = nullptr; uint32_t spanStart = 0, spanCount = 0; bool starved = false;
            if(z.streamed)
            {
                // One lease per block: every source frame this block can touch, in the stream's unrolled play order (a loop is unrolled, so a wrap needs no second span).
                const double unrolled = m_pos + double(m_wrapped);
                const int64_t first = std::max<int64_t>(0, int64_t(unrolled) - 1 - int64_t(m_entry));
                const int64_t last = int64_t(unrolled + inc * double(blockLength)) + 3 - int64_t(m_entry);
                spanStart = uint32_t(first); spanCount = uint32_t(std::clamp<int64_t>(last - first + 1, 1, stream::guardFrames));
                span = m_streams && m_lease.valid() ? m_streams->span(m_lease, spanStart, spanCount) : nullptr;
                starved = span == nullptr;
            }
            for(size_t i = 0; i < blockLength; ++i)
            {
                if(!m_gate) { out[i] = 0.0f; continue; }
                if(m_loop)
                {
                    if(m_pos >= double(z.loopEnd))
                    {
                        const double len = double(z.loopEnd - z.loopStart);   // >= 1 (loopEnd > loopStart); bounded: fmod, never a loop
                        const double before = m_pos;
                        m_pos = double(z.loopStart) + std::fmod(m_pos - double(z.loopStart), len);
                        if(!(m_pos >= double(z.loopStart) && m_pos < double(z.loopEnd))) m_pos = double(z.loopStart);
                        m_wrapped += int64_t(std::llround(before - m_pos));   // whole loop lengths taken off: the unrolled stream position stays continuous
                    }
                }
                else if(m_pos >= double(z.frames) - 1.0) { m_gate = false; out[i] = 0.0f; continue; }
                out[i] = (z.streamed ? (starved ? 0.0f : streamedSample(z, m_pos, span, spanStart, spanCount)) : sample(z, m_pos)) * m_env * m_gain * m_velGain;
                m_pos += inc;
                m_env *= m_decay;
                if(!m_loop)
                {
                    const double left = double(z.frames) - m_pos;
                    if(left < double(m_fadeFrames)) out[i] *= float(std::max(0.0, left / double(m_fadeFrames)));
                }
                if(m_env < 1.0e-5f) { m_env = 0.0f; m_gate = false; }
            }
            if(z.streamed)
            {
                // A starved block fades the last output to silence over 32 frames, then stays silent; the first good block fades in (position and envelope kept running).
                if(starved) { for(size_t i = 0; i < blockLength; ++i) out[i] = m_prevStarved ? 0.0f : m_last * float(1.0 - double(i + 1) / double(blockLength)); m_last = 0.0f; }
                else
                {
                    if(m_prevStarved) for(size_t i = 0; i < blockLength; ++i) out[i] *= float(double(i + 1) / double(blockLength));
                    m_last = out[blockLength - 1];
                }
                m_prevStarved = starved;
                if(!m_gate) releaseStream();
            }
            return true;
        }

    private:
        void releaseStream() { if(m_streams && m_lease.valid()) m_streams->end(m_lease); m_lease = stream::Lease{}; }
        // The same 4-point Hermite as sample(), reading the leased span. Neighbours are named in file coordinates `n` exactly as the in-RAM `at` does; the unrolled stream holds file
        // frame n at play index n + wrapped - entry, except the two frames before the loop that the unrolled order replaces (loop end instead of loop start - 1, and file frame 0).
        float streamedSample(const MultiZone& z, const double pos, const int16_t* span, const uint32_t spanStart, const uint32_t spanCount) const
        {
            const int64_t i = int64_t(pos); const float t = float(pos - double(i));
            const bool loop = z.loopEnd > z.loopStart;
            const auto frame = [&](const int64_t p) -> float { const int64_t k = p - int64_t(spanStart); return k >= 0 && k < int64_t(spanCount) ? float(span[k]) * (1.0f / 32768.0f) : 0.0f; };
            const auto at = [&](int64_t n) -> float
            {
                if(loop)
                {
                    if(n < 0) return m_wrapped == 0 && m_entry == 0 ? frame(0) : float(z.edgeFirst) * (1.0f / 32768.0f);
                    if(n < int64_t(z.loopStart)) return m_wrapped == 0 && n >= int64_t(m_entry) ? frame(n - int64_t(m_entry)) : float(z.edgeLoopPre) * (1.0f / 32768.0f);
                    return frame(n + m_wrapped - int64_t(m_entry));
                }
                if(n < 0 || n >= int64_t(z.frames)) return 0.0f;
                return frame(n - int64_t(m_entry));
            };
            const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * t + c2) * t + c1) * t + y1;
        }
        [[nodiscard]] double knob(const size_t i) const { return double(m_controls.words[i]) * (1.0 / 128.0); }
        // 4-point, 3rd-order Hermite (Catmull-Rom) interpolation; a loop zone wraps its neighbours, a one-shot reads zeros outside.
        static float sample(const MultiZone& z, const double pos)
        {
            const int64_t i = int64_t(pos); const float t = float(pos - double(i));
            const auto at = [&z](int64_t n) -> float
            {
                if(z.loopEnd > z.loopStart) { if(n >= int64_t(z.loopEnd)) n -= int64_t(z.loopEnd - z.loopStart); if(n < 0) n = 0; }
                else if(n < 0 || n >= int64_t(z.frames)) return 0.0f;
                return float(z.data[n]) * (1.0f / 32768.0f);
            };
            const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * t + c2) * t + c1) * t + y1;
        }

        Raw m_controls = defaultControls();
        const MultiZone* m_zone = nullptr;
        double m_pos = 0.0, m_increment = 1.0, m_ratio = 1.0;
        float m_env = 0.0f, m_decay = 1.0f, m_gain = 1.0f, m_velGain = 1.0f;
        uint32_t m_fadeFrames = 64;
        bool m_loop = false, m_gate = false, m_prepared = false;
        stream::Streams* m_streams = nullptr; stream::Lease m_lease;   // streamed zones
        uint32_t m_entry = 0; int64_t m_wrapped = 0; float m_last = 0.0f; bool m_prevStarved = false;
    };
}
