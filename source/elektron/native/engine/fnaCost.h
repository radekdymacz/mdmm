#pragma once
// What takes the load (the header CPU hover box, docs/PERFORMANCE.md "What takes the load"). An always-on, cheap account of where one audio window went:
// about 15 coarse parts (voices per machine family, track chains, track fx, track strips and sends, buses, master, limiter and loudness, resampler, the session),
// one cost per return kind and one per track (voice + chain + strip). Every 0.5 s of audio the biggest five are published as (part id, per-mille) pairs
// (snapshot word group `cpuParts`).
//
// Two ways to count, same accounts, never an effect on the audio (the meter only reads clocks and adds integers):
//  * clock (native, the JUCE host): a monotonic tick read at the lap sites, about 30 to 50 reads per 32-frame block. Only 1 block in `samplePeriod` is accounted
//    (the shares of a sampled block stand for the others), so the cost stays under 0.1 % of the core.
//  * units (WebAssembly: the AudioWorklet has no high-resolution timer): the same sites add (work units x cost of one unit from `unitTicks` and
//    `returnUnitTicks`, ticks measured by `fnaLiveBenchmark parts=1` on the clock path). Integer adds only. The shares are what is published, so a total
//    scale is not needed; the page shows the share of the audio load.
// Audio thread only. Preallocated, no locks, no allocation.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#if defined(__APPLE__)
#include <mach/mach_time.h>
#else
#include <chrono>
#endif

namespace fna::cost
{
    // The coarse parts (published ids 0..31). Order is the id; the web names them (web/next/cpu-meter.js).
    enum Part : unsigned
    {
        session = 0,   // events and control: the sequencer's events, live edits, the control pass (words, modulators, node words), due notes, fx and rest bookkeeping
        voiceTrx, voiceEfm, voiceE12, voicePi, voiceMm, voiceMi, voiceOther,   // 1..7: voices by machine family
        chains,        // 8: the recovered track chains (AM, EQ, filter pair, SRR, drive)
        trackFx,       // 9: track fx (punch, aux amount), the AUX bus and the handover to the mix
        trackMix,      // 10: track strips, inserts, the mix into the graph (the sends are in it)
        buses,         // 11: buses, bus inserts and faders, routing
        master,        // 12: master front, EQ, Dynamix, comp, DA + ANALOG
        limiter,       // 13: output limiter, trim, loudness and meters of the output
        resampler,     // 14: the host resampler
        meters,        // 15: the meter bank, probes, taps, the control fx writes and the UI snapshot
        converters,    // 16: the DA + ANALOG converter at the output (output gain, analogue model, DA level) and the ADC model of the host input
        partCount
    };
    inline constexpr unsigned returnBase = 32;    // published id of a return kind: returnBase + kind (kind < returnKinds)
    inline constexpr unsigned returnKinds = 64;
    inline constexpr unsigned trackBase = 128;    // published id of a track: trackBase + track
    inline constexpr unsigned trackCount = 128;
    inline constexpr size_t topCount = 5;
    inline constexpr uint32_t windowBlocks = 689;  // 0.5 s of 32-frame blocks at 44.1 kHz
    inline constexpr uint32_t samplePeriod = 4;    // one block in this many is accounted (both paths: the shares of the sampled blocks stand for the rest)

    struct Top { uint16_t id = 0; uint16_t permille = 0; };

    // Ticks of one work unit on the units path (WebAssembly). Order = Part. Measured: native clock path, M4 Pro, ns per unit (docs/PERFORMANCE.md).
    inline constexpr std::array<uint32_t, partCount> unitTicks = {
        100,    // session: one stretch of a block (setup, input and events, meters and taps), about three a block
        0, 0, 0, 0, 0, 0, 0,   // voices: the per-family weight in fnaEngineRender.cpp is the unit
        470,    // chains: one chain that ran (the float chain since 2026-11-01; the integer oracle was 1220)
        22,     // trackFx: one recovered track through fx and the handover
        15,     // trackMix: one recovered track's pass over the mix (four of these when it is awake: strip, inserts, the graph)
        70,     // buses: one live node (or Main) of the bus pass
        930,    // master: one block of the master front and chain
        83,     // limiter: one internal block of limiter, loudness and output meters (charged per host chunk)
        640,    // resampler: one internal block's worth of the host resampler
        80,     // meters: one block of the meter bank, probes and taps (or one snapshot write)
        4700};  // converters: one internal block of the DA + ANALOG output (about 4.5 us native with the analogue model on; the DA level alone is a few ns, units 0)
    // One return kind that ran in a block (units path), by effect-kind id (contract/schema/effect-kinds.json). Measured: Delay, Reverb, Chorus, Flanger, Phaser, Space, Plate,
    // Tape Echo, Crush, Filter; estimated from their processors' size: Vinyl, Quad, Grain Delay, Shimmer; any other kind 800.
    inline constexpr uint64_t returnTicks(const unsigned kind)
    {
        switch(kind)
        {
            case 1: return 410;    case 2: return 1230;   case 3: return 354;   case 4: return 335;   case 5: return 483;
            case 23: return 620;   case 24: return 3090;  case 25: return 600;  case 26: return 134;  case 30: return 405;
            case 43: return 500;   case 46: return 1500;  case 48: return 1200; case 50: return 3000;
            default: return 800;
        }
    }
    inline constexpr uint32_t restChainTicks = 4;    // a chain at rest (counters advanced)
    inline constexpr uint32_t trackLoopTicks = 35;    // the per-block control loops over the prepared tracks (edits, words, node words, fx and rest bookkeeping), per prepared track
    inline constexpr uint32_t eventTicks = 40;
    inline constexpr uint32_t adcTicks = 800;
    inline constexpr uint32_t restFxTicks = 12;       // a resting track's pass over fx and the handover (nothing to do: tested, skipped)
    inline constexpr uint32_t restMixTicks = 6;       // a resting track's silent block in the mix (the asleep segment without its scan)         // the ADC model of one 32-frame block of host input (analogue model on)        // one event applied in the voice loop (the loop itself walks only the awake tracks since 2026-10-28)

    class Meter
    {
    public:
        // A block begins: one block in samplePeriod is accounted (the clock reads and the per-track loops of the sites run only then).
        void beginBlock()
        {
            m_on = (m_blocks % samplePeriod == 0);
        }
        // A host chunk (the resampler, limiter and meters run once per chunk, not per internal block) begins: true on one chunk in samplePeriod.
        bool beginChunk() { return (m_chunks++ % samplePeriod) == 0; }
        // A block ends: after a window the five biggest are published and the accounts start again.
        void endBlock()
        {
            ++m_blocks;
            if(m_blocks % windowBlocks == 0) publish();
        }
        void setUnits(const bool units) { m_units = units; }
        [[nodiscard]] bool units() const { return m_units; }
        [[nodiscard]] bool on() const { return m_on; }
        [[nodiscard]] const std::array<Top, topCount>& top() const { return m_top; }
        [[nodiscard]] uint32_t windows() const { return m_windows; }
        // The last published window's account in ticks (for tests and the benchmark): part, return kind, track.
        [[nodiscard]] uint64_t lastPart(const size_t i) const { return m_lastPart[i]; }
        [[nodiscard]] uint64_t lastReturn(const size_t i) const { return m_lastReturn[i]; }
        [[nodiscard]] uint64_t lastTrack(const size_t i) const { return m_lastTrack[i]; }
        void clear() { m_part.fill(0); m_ret.fill(0); m_track.fill(0); m_top = {}; m_windows = 0; m_blocks = 0; }

        uint64_t stamp() const
        {
#if defined(__APPLE__)
            return mach_absolute_time();
#else
            return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
        }
        void addPart(const unsigned part, const uint64_t ticks) { m_part[part] += ticks; }
        void addReturn(const unsigned kind, const uint64_t ticks) { m_ret[kind < returnKinds ? kind : returnKinds - 1] += ticks; }
        void addTrack(const size_t track, const uint64_t ticks) { if(track < trackCount) m_track[track] += ticks; }

    private:
        // Total = the parts and the return kinds (a track's cost lies inside the voice and chain parts, so it is not added again).
        void publish()
        {
            uint64_t total = 0;
            for(const auto v : m_part) total += v;
            for(const auto v : m_ret) total += v;
            m_top = {};
            m_lastPart = m_part; m_lastReturn = m_ret; m_lastTrack = m_track;
            if(total)
            {
                std::array<uint64_t, topCount> best{};
                const auto offer = [&](const unsigned id, const uint64_t v)
                {
                    if(v <= best[topCount - 1]) return;
                    size_t at = topCount - 1;
                    while(at > 0 && best[at - 1] < v) { best[at] = best[at - 1]; m_top[at] = m_top[at - 1]; --at; }
                    best[at] = v;
                    m_top[at] = Top{uint16_t(id), uint16_t(std::min<uint64_t>(1000, v * 1000 / total))};
                };
                for(unsigned i = 0; i < partCount; ++i) offer(i, m_part[i]);
                for(unsigned i = 0; i < returnKinds; ++i) offer(returnBase + i, m_ret[i]);
                for(unsigned i = 0; i < trackCount; ++i) offer(trackBase + i, m_track[i]);
            }
            ++m_windows;
            m_part.fill(0); m_ret.fill(0); m_track.fill(0);
        }

        std::array<uint64_t, partCount> m_part{}, m_lastPart{};
        std::array<uint64_t, returnKinds> m_ret{}, m_lastReturn{};
        std::array<uint64_t, trackCount> m_track{}, m_lastTrack{};
        std::array<Top, topCount> m_top{};
        uint32_t m_blocks = 0, m_chunks = 0, m_windows = 0;
        bool m_on = false;
#if defined(__EMSCRIPTEN__)
        bool m_units = true;    // no high-resolution timer in the AudioWorklet
#else
        bool m_units = false;
#endif
    };

    // A stretch of the block: to() charges what passed since the last lap (clock) or units x ticks (units) and returns it. A null or idle meter does nothing.
    class Lap
    {
    public:
        explicit Lap(Meter* meter) : m_m(meter && meter->on() ? meter : nullptr), m_t(m_m && !m_m->units() ? m_m->stamp() : 0) {}
        // A chunk-level lap: charged when the chunk is the one in samplePeriod that is accounted (Meter::beginChunk).
        static Lap chunk(Meter& meter) { return Lap(&meter, meter.beginChunk()); }
        void skip() { if(m_m && !m_m->units()) m_t = m_m->stamp(); }
        [[nodiscard]] bool live() const { return m_m != nullptr; }
        uint64_t spend(const uint64_t unitsTicks)
        {
            if(!m_m) return 0;
            if(m_m->units()) return unitsTicks;
            const auto n = m_m->stamp();
            const auto d = n - m_t;
            m_t = n;
            return d;
        }
        uint64_t to(const Part part, const uint32_t units = 1)
        {
            if(!m_m) return 0;
            const auto v = spend(uint64_t(units) * unitTicks[part]);
            m_m->addPart(part, v);
            return v;
        }
        // A stretch whose units-path cost is given in ticks (not units x unitTicks[part]).
        uint64_t toTicks(const Part part, const uint64_t unitsTicks)
        {
            if(!m_m) return 0;
            const auto v = spend(unitsTicks);
            m_m->addPart(part, v);
            return v;
        }
        // A track's stretch (a chain, a strip): the part and the track both get it.
        uint64_t toTrack(const Part part, const size_t track, const uint32_t units = 1)
        {
            if(!m_m) return 0;
            const auto v = spend(uint64_t(units) * unitTicks[part]);
            m_m->addPart(part, v);
            m_m->addTrack(track, v);
            return v;
        }
        uint64_t toReturn(const unsigned kind, const uint64_t unitsTicks)
        {
            if(!m_m) return 0;
            const auto v = spend(unitsTicks);
            m_m->addReturn(kind, v);
            return v;
        }
        [[nodiscard]] Meter* meter() const { return m_m; }
    private:
        Lap(Meter* meter, const bool on) : m_m(on ? meter : nullptr), m_t(m_m && !m_m->units() ? m_m->stamp() : 0) {}
        Meter* m_m;
        uint64_t m_t;
    };
}
