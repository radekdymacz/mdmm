#pragma once

#include <cstddef>

#include "fnaMmArith.h"
#include "fnaMmRomSet.h"

#include <cstdint>

namespace fna
{
    // The three Monomachine envelopes of the track chain, one step per 16-frame block (docs/MACHINES.md (MM envelopes (review record))).
    // Every member is a DSP word; control words are in the CPU block domain (knob << 16). The table index of a
    // word is word >> 16 and must lie in 0..127 (CPU words are 0..$7f0000).
    namespace mmenv
    {
        // The tables are the chain's switchable set (fnaMmRomSet.h): the original words or the independent alternatives.
        inline int32_t attackStep(int32_t word, const MmRomSet& rom) { return rom.envAttack[size_t(word >> 16) & 127]; }
        inline int32_t decayFactor(int32_t word, const MmRomSet& rom) { return rom.envDecay[size_t(word >> 16) & 127]; }
        inline int32_t decayFactorRounded(int32_t word, const MmRomSet& rom) { return rom.envDecay[size_t(mmArith::roundIndex(word)) & 127]; }
        inline int32_t fallStep(int32_t word, const MmRomSet& rom) { return rom.envFall[size_t(mmArith::roundIndex(word)) & 127]; }
    }

    // Filter envelope: attack, one block of hold, linear decay (P:$4ff..$536).
    struct MmFilterEnvelope
    {
        int32_t reset = 0, state = 0, level = 0, hold = 0;

        void step(int32_t attackWord, int32_t decayWord, const MmRomSet& rom = MmRomSet::standard())
        {
            using namespace mmArith;
            if(reset == 1) { state = 0; level = 0; reset = 0; }
            if(state == 0)
            {
                const int64_t sum = acc(level) + acc(mmenv::attackStep(attackWord, rom));
                if(extension(sum)) { state = 1; hold = 1; }
                level = lim(sum);
                return;
            }
            if(state == 1)
            {
                // the hold length is the product of a cleared accumulator: zero
                const int64_t count = acc(hold) + acc(1);
                if(count < 0) { hold = lim(count); return; }
                state = 2;
            }
            const int64_t next = acc(level) - acc(mmenv::fallStep(decayWord, rom));
            level = next < 0 ? 0 : lim(next);
        }
    };

    // Amplifier envelope: attack, hold, decay (command 1 starts, 2 releases, 3 kills) (P:$88e..$8d7).
    struct MmAmpEnvelope
    {
        int32_t state = 0, level = 0, hold = 0;

        // command: the note mailbox word. holdUnit: Y(B+$23).
        void step(int32_t command, int32_t attackWord, int32_t holdWord, int32_t decayWord, int32_t releaseWord, int32_t holdUnit,
                  const MmRomSet& rom = MmRomSet::standard())
        {
            using namespace mmArith;
            if(command == 1) state = 0;
            if(command >= 2) state = command == 3 ? 4 : 3;
            if(state == 0)
            {
                const int64_t sum = acc(level) + acc(mmenv::attackStep(attackWord, rom));
                level = lim(sum);
                if(extension(sum)) { state = 1; hold = 1; }
                return;
            }
            if(state == 1)
            {
                const int32_t h = holdWord < 0x10000 ? 0 : holdWord;
                const int32_t x1 = lim(mpy(holdUnit, h));
                const int64_t limit = mpy(x1, 0x791fd0) * 2;
                const int64_t count = acc(hold) + acc(1);
                if(count > limit) { state = 2; return; }
                hold = lim(count);
                return;
            }
            int32_t control;
            if(state == 2) control = decayWord;
            else if(state == 4) control = 0x200000;
            else control = releaseWord;
            level = lim(-mpy(level, mmenv::decayFactorRounded(control, rom)));
        }
    };

    // Multi envelope: shared by the three tracks of a DSP, advanced by slot 0 only (P:$4a8..$4f4).
    struct MmMultiEnvelope
    {
        int32_t state = 0, level = 0x7fffff, mailbox = 0;

        void step(int32_t attackWord, int32_t decayWord, int32_t sustainWord, int32_t releaseWord, const MmRomSet& rom = MmRomSet::standard())
        {
            using namespace mmArith;
            if(mailbox != 0) state = mailbox;
            mailbox = 0;
            switch(state)
            {
            case 1:
            {
                const int64_t sum = acc(level) + acc(mmenv::attackStep(attackWord, rom));
                level = lim(sum);
                if(extension(sum)) state = 4;
                break;
            }
            case 4:
            {
                const int64_t sustain = mpy(sustainWord, sustainWord);
                const int64_t next = -mpy(level, mmenv::decayFactor(decayWord, rom));
                if(next <= sustain) state = 5;
                else level = lim(next);
                break;
            }
            case 5: level = lim(mpy(sustainWord, sustainWord)); break;
            case 2: level = lim(-mpy(level, mmenv::decayFactor(releaseWord, rom))); break;
            default: level = 0x7fffff; break;
            }
        }
    };
}
