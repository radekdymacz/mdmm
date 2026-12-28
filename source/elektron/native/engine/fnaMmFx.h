#pragma once
// The Monomachine FX machines (descriptors 12..19 of OS 1.32B, engine ids 79..85): common vocabulary.
//
// An FX machine is a machine voice with an input block. The track dispatcher (P:$126..$13c, docs/MACHINES.md (Monomachine FX machines and the bus model (review record))) points x:(r0) at a 32-word stereo
// block (the bus the routing word selects, or the audio-input buffer) before the machine's render routine runs; the routine reads the 32 words,
// processes them and writes 32 words to Y:$100.. like every machine voice, and the track chain follows. Per machine, three static functions over the
// per-track record: init (machine change), trigger, render(record, context, in, out).
#include "fnaMmRecord.h"
#include <array>
#include <cstdint>

namespace fna::mm
{
    struct FxRomReader;
    class SwaveRom;

    // The processor's external RAM that three of the FX machines use for their delay memory (X/Y words at $1134c4..$137000 in the original;
    // here a flat array indexed from its base). The machine keeps absolute DSP addresses in its record words (set up by the machine's init from the
    // processor slot), the context maps them. Empty for machines that need none.
    struct FxContext
    {
        int32_t* ram = nullptr;
        uint32_t ramBase = 0, ramWords = 0;
        int64_t increment = 0;           // the phase increment the pitch stage hands to a pitched machine in `a` (FX-RINGMOD)
        const FxRomReader* rom = nullptr;    // the ROM words the effects read (null: the original words)
        const SwaveRom* swave = nullptr;     // FX-RINGMOD's carrier tables, source-aware (null: the original words)
        const int32_t* external = nullptr; // the 64-word external audio-input ring FX-RINGMOD reads (loaded to the scratch words $100..$13f); null: zeros
        uint32_t inputAddress = 0;       // the DSP address of the input block of the call (FX-REVERB stores it in its record)
        const int32_t* sine = nullptr;   // the 8192-word Monomachine sine (SineTable::data()), read by the modulated effects
        // X and Y see the same words of this RAM (the original's bridged SRAM); an address outside reads 0 and is ignored on a write.
        [[nodiscard]] int32_t ramRead(const uint32_t address) const { const uint32_t i = (address & 0xffffff) - ramBase; return i < ramWords ? ram[i] : 0; }
        void ramWrite(const uint32_t address, const int32_t word) const { const uint32_t i = (address & 0xffffff) - ramBase; if(i < ramWords) ram[i] = word; }
    };

    // Block of the input or output of one machine call: 16 frames, left and right interleaved.
    using FxBlock = std::array<int32_t, 32>;
}
