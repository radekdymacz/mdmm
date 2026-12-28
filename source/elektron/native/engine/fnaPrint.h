#pragma once

// Print to slot (docs/ENGINE.md "Reverse and print"): what one source adds to the mix (a track at its dry tap, a user bus, or a return's wet output),
// rendered offline on the one engine for N bars at the project tempo into a sample slot of the project. The slot then plays forward or reversed on the
// sample player (ROM-nn), like any loaded sample. Plain data and pure helpers here; Session::printNow does the render.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    struct PrintSpec
    {
        enum Kind : uint8_t { Track = 0, Bus = 1, Return = 2 };
        enum Flags : uint8_t { Reverse = 1, Normalise = 2 };
        static constexpr float maxBars = 16.0f;      // a print is a phrase, not a song
        static constexpr double maxSeconds = 32.0;   // and never longer than this, whatever the tempo

        uint8_t kind = Return;
        uint16_t index = 0;      // track, user bus or return index
        int16_t hit = -1;        // the track triggered once at the start; -1 = the pattern plays from its first step
        float velocity = 1.0f;   // of the hit
        float bars = 1.0f;       // length in bars of four beats at the project tempo (0 < bars <= maxBars)
        uint32_t slot = 0;       // the sample slot (1..sampleSlots) that receives it
        float peakDb = -6.0f;    // with Normalise: the peak of the printed sample in dBFS
        uint8_t flags = 0;       // Reverse: the sample is written backwards (the exact mirror, sample for sample); Normalise: peak to peakDb

        [[nodiscard]] bool valid() const
        {
            return kind <= Return && slot >= 1 && std::isfinite(bars) && bars > 0.0f && bars <= maxBars && std::isfinite(velocity) && velocity >= 0.0f && velocity <= 4.0f &&
                   std::isfinite(peakDb) && peakDb >= -60.0f && peakDb <= 0.0f && (flags & ~uint8_t(Reverse | Normalise)) == 0;
        }
        bool operator==(const PrintSpec& o) const
        {
            return kind == o.kind && index == o.index && hit == o.hit && velocity == o.velocity && bars == o.bars && slot == o.slot && peakDb == o.peakDb && flags == o.flags;
        }
        bool operator!=(const PrintSpec& o) const { return !(*this == o); }
    };

    struct PrintResult
    {
        bool ok = false;
        size_t frames = 0;      // printed frames (project rate)
        uint64_t hash = 0;      // FNV-1a 64 of the slot's packed words (the printed sample as the player reads it)
        float peak = 0.0f;      // the source's peak before normalising (linear, mix level)
        const char* error = "";
    };

    namespace print
    {
        constexpr size_t fadeInFrames = 32;     // under 1 ms: the onset stays sharp, no step at the edge
        constexpr size_t fadeOutFrames = 441;   // 10 ms at 44.1 kHz: a tail cut at the bar line ends at zero
        // The printed mix-level signal into the sample player's scale: a sample played at the default level comes back at the level it was printed at
        // (fnaPrintTest calibrates it). The player's output is on the word scale, the mix sits 4x above it.
        constexpr float sampleScale = 0.25f;

        // Frames of `bars` bars of four beats at `bpm` and `rate`, bounded by maxSeconds.
        inline size_t framesFor(const double bars, const double bpm, const double rate)
        {
            if(!(bars > 0.0) || !(bpm > 0.0) || !(rate > 0.0)) return 0;
            const double seconds = std::min(PrintSpec::maxSeconds, bars * 4.0 * 60.0 / bpm);
            return size_t(std::llround(seconds * rate));
        }
        // Raised-cosine fades at both edges, in place (deterministic: no state, no randomness). Either direction of play then starts and ends at zero.
        inline void edgeFades(float* x, const size_t n)
        {
            const size_t fin = std::min(fadeInFrames, n / 2), fout = std::min(fadeOutFrames, n / 2);
            constexpr double pi = 3.14159265358979323846;
            for(size_t i = 0; i < fin; ++i) x[i] *= float(0.5 - 0.5 * std::cos(pi * double(i) / double(fin)));
            for(size_t i = 0; i < fout; ++i) x[n - 1 - i] *= float(0.5 - 0.5 * std::cos(pi * double(i) / double(fout)));
        }
        inline uint64_t fnv(const uint32_t* words, const size_t n)
        {
            uint64_t h = 1469598103934665603ull;
            for(size_t i = 0; i < n; ++i) for(int b = 0; b < 4; ++b) { h ^= (words[i] >> (8 * b)) & 0xffu; h *= 1099511628211ull; }
            return h;
        }
    }
}
