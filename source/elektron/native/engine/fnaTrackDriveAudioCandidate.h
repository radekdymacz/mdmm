#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace fna
{
    // Independently implemented drive/DC audio contract. Plans are raw signed24
    // gain words supplied by the caller; no original gain table or knob designer
    // is embedded. See MD-TRACK-DRIVE-AUDIO-GATE.md for measured scope.
    class TrackDriveAudioCandidate
    {
    public:
        using Audio = std::array<int32_t, 32>;
        struct Plan { int32_t inputGain = 0, outputGain = 0; };
        struct State
        {
            int32_t previousInput = 0, previousGain = 0, output = 0;
            uint32_t fraction = 0;
        };

        const State& state() const { return m_state; }
        // The make-up gain word of a plan, as processBlock computes it (the float chain reads it, fnaMdTrackChainFloat.h).
        static int32_t gainWord(const Plan& plan) { return sampleWord(2 * int64_t(plan.outputGain) * compensation); }
        void reset() { m_state = {}; }
        bool setState(const State& state)
        {
            if(!word(state.previousInput) || !word(state.previousGain) ||
               !word(state.output) || state.fraction >= fractionScale) return false;
            m_state = state;
            return true;
        }

        // Invalid plans/input preserve state and output. Exact in-place blocks
        // are supported; all work is bounded integer arithmetic with no allocation.
        bool processBlock(const Plan& plan, const Audio& input, Audio& output)
        {
            if(!word(plan.inputGain) || !word(plan.outputGain)) return false;
            for(auto sample : input) if(!word(sample)) return false;
            const auto gain = sampleWord(2 * int64_t(plan.outputGain) * compensation);
            auto next = m_state;
            int64_t accumulator = int64_t(next.output) * fractionScale + next.fraction;
            for(unsigned n = 0; n < input.size(); ++n)
            {
                const auto driven = sampleWord(wrap56(1024 * int64_t(input[n]) * plan.inputGain));
                accumulator = wrap56(accumulator - 2 * int64_t(next.previousGain) * next.previousInput -
                    2 * leak * next.output + 2 * int64_t(driven) * gain);   // next.output is sampleWord(accumulator) of the step before (M52)
                next.output = sampleWord(accumulator);
                next.previousInput = driven;
                next.previousGain = gain;
                output[n] = next.output;
            }
            // Save low fraction without signed48 limiting; next block starts
            // from the saturated output word plus this retained fraction.
            next.fraction = static_cast<uint32_t>(static_cast<uint64_t>(accumulator) & 0xffffffu);
            m_state = next;
            return true;
        }

    private:
        static constexpr int64_t scale = int64_t(1) << 23;
        static constexpr int64_t fractionScale = int64_t(1) << 24;
        static constexpr int64_t compensation = 0x7fdf3b;
        static constexpr int64_t leak = 16777;
        static bool word(int32_t value) { return value >= -scale && value < scale; }
        static int64_t wrap56(int64_t value)
        {
            constexpr uint64_t modulus = uint64_t(1) << 56;
            const auto bits = static_cast<uint64_t>(value) & (modulus - 1);
            return bits < modulus / 2 ? static_cast<int64_t>(bits)
                                      : static_cast<int64_t>(bits) - static_cast<int64_t>(modulus);
        }
        static int32_t sampleWord(int64_t accumulator)
        {
            const auto whole = accumulator >> 24;   // arithmetic shift = floor(accumulator / 2^24)
            return static_cast<int32_t>(std::clamp(whole, -scale, scale - 1));
        }
        // The amplified product is at most2^56 in magnitude. The recurrence
        // updates a signed56 accumulator with bounded signed24 products, so
        // every pre-wrap intermediate fits int64 without undefined overflow.
        State m_state;
    };
}
