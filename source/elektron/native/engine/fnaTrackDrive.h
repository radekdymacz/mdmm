#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independently authored hard-clip/compensated-DC candidate from the
    // equations and compact gain fits in MD-DRIVE-CANDIDATE.md. Saturated
    // feedback and block state follow MD-DRIVE-OVERLOAD.md; this is not full
    // fixed-point emulation. No firmware tables or hidden gain normalization.
    class TrackDriveCandidate
    {
    public:
        static constexpr double dcPole = 1.0 - 16777.0 / 8388608.0;
        static constexpr double positiveLimit = 1.0 - 1.0 / 8388608.0;

        bool configure(double rawDrive, uint32_t transitionSamples = 0)
        {
            if(!std::isfinite(rawDrive) || rawDrive < 0 || rawDrive > 16383 ||
               std::floor(rawDrive) != rawDrive) return false;
            const auto index = std::floor(rawDrive / 64.0);
            const auto factor = std::pow(64.0, index / 255.0);
            // The normalized positive 24-bit gain word cannot reach exactly one.
            const auto input = std::min(8.0 * factor, 512.0 * positiveLimit);
            const auto output = (0x7fdf3b / 8388608.0) * std::max(1.0 / 16.0, 1.0 / factor);
            if(input != m_inputGain || output != m_outputGain || transitionSamples == 0)
            {
                m_inputGain = input;
                m_outputGain = output;
                for(auto& channel : m_channels)
                {
                    channel.remaining = transitionSamples;
                    if(!transitionSamples) { channel.inputGain=input; channel.outputGain=output; }
                }
            }
            return true;
        }

        // Explicit analysis reset, including internal 32-frame origin zero;
        // no claim about original trigger/kit reset. Control changes retain
        // previous gain, clipped input, DC history and internal block position.
        void reset()
        {
            m_channels = {};
            for(auto& state : m_channels) { state.inputGain=m_inputGain; state.outputGain=m_outputGain; }
        }

        float process(float input, size_t channel)
        {
            if(channel >= m_channels.size()) return 0;
            auto& state = m_channels[channel];
            // Nonfinite input is outside the PCM reference domain. Preserve
            // history, rather than poisoning future valid audio.
            if(!std::isfinite(input)) return 0;
            // A scaled source first wraps in the original wide-accumulator
            // amplitude domain, then its word read saturates. Generated gain
            // fits can disagree at this discontinuity; see MD-DRIVE-OVERLOAD.
            if(state.remaining)
            {
                state.inputGain += (m_inputGain-state.inputGain)/state.remaining;
                state.outputGain += (m_outputGain-state.outputGain)/state.remaining;
                if(--state.remaining == 0) { state.inputGain=m_inputGain; state.outputGain=m_outputGain; }
            }
            const double amplified = state.inputGain * input;
            const double wrapped = amplified - 512.0 * std::floor((amplified + 256.0) / 512.0);
            const double clipped = saturate(wrapped);
            // Leak feedback reads the saturated previous output while the
            // running accumulator itself retains overshoot inside the block.
            state.output += state.outputGain * clipped - state.previousGain * state.previousInput -
                            (1.0 - dcPole) * saturate(state.output);
            state.previousGain = state.outputGain;
            state.previousInput = clipped;
            const double output = saturate(state.output);
            // The original shared stage stores a saturated word at each 32-frame
            // boundary. This float candidate omits the retained sub-word fraction.
            // Origin zero is explicit experiment state, independent of host buffers.
            if(++state.blockPosition == 32)
            {
                state.blockPosition = 0;
                state.output = output;
            }
            return static_cast<float>(output);
        }

        [[nodiscard]] double inputGain() const { return m_inputGain; }
        [[nodiscard]] double outputGain() const { return m_outputGain; }

    private:
        struct Channel
        {
            double inputGain = 8, outputGain = 0x7fdf3b / 8388608.0;
            uint32_t remaining = 0;
            double previousGain = 0;
            double previousInput = 0;
            double output = 0;
            unsigned blockPosition = 0;
        };
        static double saturate(double value) { return std::clamp(value, -1.0, positiveLimit); }
        double m_inputGain = 8;
        double m_outputGain = 0x7fdf3b / 8388608.0;
        std::array<Channel, 2> m_channels{};
    };
}
