#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace fna
{
    // Original-derived EQ audio arithmetic, independently implemented from the
    // measured state/recurrence contract. No coefficient generator or firmware
    // state lifecycle is implied. Caller supplies signed PCM24 coefficients.
    class TrackEqAudioCandidate
    {
    public:
        using Coefficients = std::array<int32_t, 5>;
        using Audio = std::array<int32_t, 32>;
        struct State
        {
            int32_t input1 = 0, input2 = 0, output1 = 0, output2 = 0;
            uint32_t fraction = 0;
            friend bool operator==(const State& a, const State& b)
            { return a.input1 == b.input1 && a.input2 == b.input2 && a.output1 == b.output1 && a.output2 == b.output2 && a.fraction == b.fraction; }
        };

        const State& state() const { return m_state; }
        void reset() { m_state = {}; }
        bool setState(const State& state)
        {
            if(!word(state.input1) || !word(state.input2) ||
               !word(state.output1) || !word(state.output2) || state.fraction >= fractionScale)
                return false;
            m_state = state;
            return true;
        }

        // Validate the entire block before touching output or history. Exact
        // input/output aliasing is supported. No allocation or floating-point DSP.
        bool processBlock(const Coefficients& coefficients, const Audio& input, Audio& output)
        {
            for(auto coefficient : coefficients) if(!word(coefficient)) return false;
            for(auto sample : input) if(!word(sample)) return false;
            auto next = m_state;
            int64_t accumulator = int64_t(next.output1) * fractionScale + next.fraction;
            for(unsigned n = 0; n < input.size(); ++n)
            {
                const auto sample = input[n];
                accumulator += 2 * (int64_t(coefficients[0]) * next.output2 +
                    2 * int64_t(coefficients[1]) * next.output1 +
                    int64_t(coefficients[2]) * next.input2 +
                    int64_t(coefficients[3]) * next.input1 + int64_t(coefficients[4]) * sample);
                const auto whole = accumulator >> 24;   // arithmetic shift = floor(accumulator / 2^24) (M52)
                const auto result = static_cast<int32_t>(std::clamp(whole, -wordScale, wordScale - 1));
                next.input2 = next.input1;
                next.input1 = sample;
                next.output2 = next.output1;
                next.output1 = result;
                output[n] = result;
            }
            // Unlike the filter's saved fractions, this EQ store takes the low
            // 24 bits of the running accumulator without signed48 saturation.
            next.fraction = static_cast<uint32_t>(static_cast<uint64_t>(accumulator) & 0xffffffu);
            m_state = next;
            return true;
        }

    private:
        static constexpr int64_t wordScale = int64_t(1) << 23;
        static constexpr int64_t fractionScale = int64_t(1) << 24;
        static bool word(int32_t value) { return value >= -wordScale && value < wordScale; }
        // A valid call starts within 48 bits and adds at most six 2^47 terms
        // per frame. 32 frames remain below 193*2^47 < 2^55: no signed56 wrap
        // or int64 overflow can occur in the admitted domain.
        State m_state;
    };
}
