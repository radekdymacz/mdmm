#pragma once
// The Monomachine bus model of one processor (docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 7, docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): how the tracks' chain outputs are accumulated, what an
// FX machine reads, and how the buses reach the output. Exact against the track dispatcher of OS 1.32B in the DSP56300 interpreter (stage gates
// `busgate`, `busmix` and the three-track run `busrun`, private).
//
// Per processor (three tracks) the dispatcher keeps five 32-word stereo buffers (16 frames, left and right interleaved):
//   * the three buses AB, CD, EF (x:$240..$242 point at them): the tracks' chain outputs are added into them; they start each block with what the
//     serial link brought in (DSP2: cleared by a DMA fill; DSP1: DSP2's final AB, CD, EF and tap of the block before, receiveLink());
//   * the "tap" (x:$243): the last track's chain output (the delay stage writes every track's output there as well), or an external audio input copy; two buffer sets
//     alternate, so the first track of DSP2 reads the tap of two blocks ago, and DSP1's tap starts with DSP2's (receiveLink);
//   * per track a mono buffer of 16 words, (left + right) / 2 of the track's chain output (x:$24b walks 3 x 16 words per block; consumer: the output stage).
// The routing word of a track is Y(B-3) (x:$245 while the track runs):
//   bits 0, 1, 2   the chain output is added to bus AB, CD, EF;
//   bit 3          the track is an FX insert: for each bus its output goes to, flag 12 / 13 / 14 (the same bus index) turns the add into a copy (the FX output
//                  REPLACES the bus: an insert effect); without bit 3 the flags are ignored and the output always adds;
//   bit 4          the machine's input is the tap (the previous track's output, or the audio input);
//   bits 12, 13    the machine's input is bus AB (12), else CD (13), else EF, when bit 4 is clear;
//   bits 6, 7      before the machine runs, an audio input is copied into the tap: bit 6 alone = input channel A (even words) to left and right, bit 7 alone =
//                  channel B (odd words), both = the stereo pair as it is;
//   bits 3 and 4   also set the machine's tuning word x:$1 to the constant $400000 (pitched machines read it; FX machines ignore it).
// All of this is code that runs for every track whatever the machine is: an FX machine is a machine that reads the block that x:(r0) points at.
#include "fnaMmDsp.h"
#include <array>
#include <cstdint>

namespace fna::mm
{
    class MmBus
    {
    public:
        static constexpr size_t words = 32, monoWords = 16, slots = 3;
        using Block = std::array<int32_t, words>;

        static constexpr uint32_t toAb = 1u << 0, toCd = 1u << 1, toEf = 1u << 2, insert = 1u << 3, fromTap = 1u << 4, audioA = 1u << 6, audioB = 1u << 7,
                                  flagAb = 1u << 12, flagCd = 1u << 13, flagEf = 1u << 14;
        static constexpr int32_t fixedTune = 0x400000;   // x:$1 for a track with routing bit 3 or 4

        struct Input
        {
            const Block* block;   // what x:(r0) points at
            int32_t tuneWord;     // x:$1
        };

        MmBus() { clear(); }
        // A block starts: no upstream data (the product has no serial link in).
        void clear() { for(auto& b : m_bus) b.fill(0); m_tap.fill(0); for(auto& m : m_mono) m.fill(0); }

        // The bus carries on from another processor (DSP1 receives DSP2's buses into its own before its tracks add).
        void load(const std::array<Block, 3>& buses) { m_bus = buses; }

        // The serial link between the two processors (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)) "The serial link"): at the end of its block DSP2 sends four 32-word lines over ESSI0
        // (one DMA, two-dimensional: its buses AB, CD, EF and the tap, final after its three tracks, inserts included) and DSP1 starts its next block with them in its own
        // AB, CD, EF and tap, so DSP1's block n begins with DSP2's block n - 1. (The 48 mono words travel as well, for the 6xMONO output mode: not modelled.)
        void receiveLink(const MmBus& producer) { m_bus = producer.m_bus; m_tap = producer.m_tap; for(auto& m : m_mono) m.fill(0); }

        // Before the track's machine: the audio-input copy (bits 6, 7), `rx` = the 16 stereo frames of the input half-buffer.
        void loadAudioInput(const uint32_t routing, const Block& rx)
        {
            const bool a = (routing & audioA) != 0, b = (routing & audioB) != 0;
            if(a && b) m_tap = rx;
            else if(a) for(size_t i = 0; i < 16; ++i) { m_tap[2 * i] = rx[2 * i]; m_tap[2 * i + 1] = rx[2 * i]; }
            else if(b) for(size_t i = 0; i < 16; ++i) { m_tap[2 * i] = rx[2 * i + 1]; m_tap[2 * i + 1] = rx[2 * i + 1]; }
        }

        // The machine's input block and tuning word (P:$126..$13c).
        [[nodiscard]] Input input(const uint32_t routing, const int32_t machineTune) const
        {
            const int32_t tune = (routing & (insert | fromTap)) != 0 ? fixedTune : machineTune;
            if((routing & fromTap) != 0) return {&m_tap, tune};
            if((routing & flagAb) != 0) return {&m_bus[0], tune};
            if((routing & flagCd) != 0) return {&m_bus[1], tune};
            return {&m_bus[2], tune};
        }

        // After the track's chain (P:$14e..$16e): the tap, the mono word and the bus writes.
        void write(const uint32_t routing, const Block& chainOut, const std::array<int32_t, monoWords>& mono, const size_t slot)
        {
            m_tap = chainOut;
            if(slot < slots) m_mono[slot] = mono;
            const uint32_t to[3] = {toAb, toCd, toEf}, flag[3] = {flagAb, flagCd, flagEf};
            for(size_t b = 0; b < 3; ++b)
            {
                if((routing & to[b]) == 0) continue;
                const bool copy = (routing & insert) != 0 && (routing & flag[b]) != 0;
                for(size_t i = 0; i < words; ++i) m_bus[b][i] = copy ? chainOut[i] : limitWord(int64_t(m_bus[b][i]) * (int64_t(1) << 24) + int64_t(chainOut[i]) * (int64_t(1) << 24));
            }
        }

        // The sum mode of the output stage (P:$1ad..$1c1 of the first processor): AB = AB + CD + EF, each term times $7fffff (the DSP's unity multiply).
        void mixdown()
        {
            for(size_t i = 0; i < words; ++i)
            {
                int64_t acc = mpy(m_bus[0][i], 0x7fffff);
                acc = mac(acc, m_bus[1][i], 0x7fffff);
                acc = mac(acc, m_bus[2][i], 0x7fffff);
                m_bus[0][i] = limitWord(acc);
            }
        }

        // State access for the gates and for a host that feeds the tap or a bus itself.
        void setBus(const size_t i, const Block& b) { m_bus[i] = b; }
        void setTap(const Block& b) { m_tap = b; }
        [[nodiscard]] const Block& bus(const size_t i) const { return m_bus[i]; }
        [[nodiscard]] const Block& tap() const { return m_tap; }
        [[nodiscard]] const std::array<int32_t, monoWords>& mono(const size_t slot) const { return m_mono[slot]; }

    private:
        std::array<Block, 3> m_bus{};
        Block m_tap{};
        std::array<std::array<int32_t, monoWords>, slots> m_mono{};
    };
}
