#pragma once
// Per-part timing of the live render (M52, docs/PERFORMANCE.md "CPU profile"). Compiled in only with -DFNA_PROFILE=1 (the
// benchmark's `profile` target); otherwise every macro is empty and the audio path is untouched. Single audio thread only.
#include <array>
#include <chrono>
#include <cstdint>

#if defined(FNA_PROFILE) && FNA_PROFILE
namespace fna::prof
{
    enum Part : unsigned
    {
        evSetup, evEdits, evWords, evMixerWords, evFxBegin, evVoices, tcCopy, tcGenAm, tcAmEq, tcQuant, tcFilter, tcSrrDrive, tcRawDrive, tcCommit, fpCopy, fpTransition, fpUpper, fpLower, evTrackChain, evTrackFx, evTrackMix, evBusDecode, evReturns, evInserts, evBusRoute, evBusOther, evAux,
        sePre, seSetup, seInput, seMeters, seRepeatFront, seMaster, sePushOut, seResample, seLimiter, seLoudness, seMeterBlock, seDelta, seSnapshot, seOther,
        partCount
    };
    inline const char* const names[partCount] = {
        "engine: due notes + rest start", "engine: live edits", "engine: live words (clock, node mods, words)", "engine: mixer words + reinit", "engine: fx begin block", "engine: voices (all machines, per frame)", "  chain: state copy in", "  chain: generated AM (wave)", "  chain: AM + EQ per sample", "  chain: quantise to PCM24", "  chain: filter pair", "  chain: SRR + drive", "  chain: raw drive", "  chain: commit state + out", "    filter: copy + validate", "    filter: coefficient transitions", "    filter: upper edge", "    filter: lower edge", "engine: track chain (AM, EQ, filter, SRR, drive)", "engine: track fx (punch, duck, aux amount)",
        "engine: track strip, inserts, mix into graph", "graph: summing decode of buses", "graph: returns (all kinds)", "graph: bus inserts", "graph: bus fader, encode, routes", "graph: other",
        "engine: AUX bus", "session: collect events + reverb mod", "session: returns edits + perf", "session: host input + ADC", "session: meter bank + taps", "session: beat repeat + master front", "session: master (EQ, Dynamix, comp)",
        "session: push live output", "session: host resampler", "session: output limiter", "session: loudness meter", "session: peak/RMS meter block", "session: delta", "session: snapshot write", "session: other"};
    inline std::array<uint64_t, partCount> ns{};
    inline std::array<uint64_t, 64> returnNs{};
    inline uint64_t now() { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
    struct Lap
    {
        uint64_t t = now();
        void to(const Part part) { const auto n = now(); ns[part] += n - t; t = n; }
        void skip() { t = now(); }
    };
}
#define FNA_LAP_BEGIN(lap) ::fna::prof::Lap lap
#define FNA_LAP(lap, part) (lap).to(::fna::prof::part)
#define FNA_LAP_SKIP(lap) (lap).skip()
#else
#define FNA_LAP_BEGIN(lap) (void)0
#define FNA_LAP(lap, part) (void)0
#define FNA_LAP_SKIP(lap) (void)0
#endif
