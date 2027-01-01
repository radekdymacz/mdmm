#pragma once
// The recorded samples of the original machines, when a build has them. They are no part of the engine and not under its licence: they come in a
// folder of their own (originalSamples/ beside this one, made by scripts/mdmm-original-samples.py, with its own licence notice), and the build
// compiles them in when that folder is there (FNA_ORIGINAL_SAMPLES). Without them every span below is empty and the engine plays its own sounds.
//
// Only recordings and sampled waves belong here: no computed table, no coefficient, no address of the original's memory. The words are as the
// machines hold them, 24-bit signed (two 12-bit codes a word, or one 24-bit sample), so the players need no second form.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    struct OriginalWords
    {
        const int32_t* words = nullptr;
        size_t count = 0;
        // Whether it is there and has the length its player expects.
        [[nodiscard]] bool is(const size_t _count) const { return words && count == _count; }
    };

    // A sample of the Machinedrum's ROM slots as the machine comes from the factory, 16-bit mono.
    struct OriginalSlot
    {
        const int16_t* pcm = nullptr;
        size_t frames = 0;
        uint32_t rate = 0;
        const char* name = "";
        int32_t loop = -1, loopEnd = 0;   // from where to where it goes on sounding, in samples, and nothing after that plays; negative: it ends
    };

    struct OriginalSamples
    {
        std::array<OriginalWords, 21> e12;      // Machinedrum E12: by the player's sample number
        OriginalWords piBd, piSd, piMt, piMl, piRs;   // Machinedrum P-I: the hits that excite BD, SD, MT, ML and RS
        std::array<OriginalSlot, 48> romSlots;  // Machinedrum ROM-01 to ROM-48
        OriginalWords dproWaves;                // Monomachine DPRO-WAVE: 33 waves of 256 words
        std::array<OriginalWords, 24> dproDrums;  // Monomachine DPRO-BBOX
        OriginalWords dproFrames;               // Monomachine DPRO-DDRW and DENS: 64 waves of 2,048 words
    };

    // What this build has. The tables read it once, when they are generated.
    const OriginalSamples& originalSamples();
    // Tests: other samples in their place, before the first engine is made. Null: the build's.
    void setOriginalSamplesForTest(const OriginalSamples* _samples);
}
