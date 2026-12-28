#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent realization of the bounded SRR recurrence documented in
    // MD-TRACK-AM-SRR-DRIVE-REVIEW. Controls are the raw 14-bit DSP domain,
    // not a recovered CPU/front-panel map. No firmware tables or PCM assets.
    class TrackRateReductionCandidate
    {
    public:
        struct State
        {
            uint32_t phase = 0;
            float held = 0;
        };

        // Control changes preserve both channels' residual phase and held PCM.
        // Reject invalid plans without changing configuration or sample state.
        bool configure(double rawControl, uint32_t transitionSamples = 0)
        {
            if(!std::isfinite(rawControl) || rawControl < 0 || rawControl > 16383 ||
               std::floor(rawControl) != rawControl)
                return false;
            const auto shifted = static_cast<uint64_t>(rawControl) + 16384;
            const auto target = static_cast<uint32_t>((shifted * shifted) / 2097152 - 112);
            if(target != m_threshold || transitionSamples == 0)
            {
                m_threshold = target;
                for(auto& ramp : m_ramps)
                {
                    ramp.remaining=transitionSamples;
                    if(!transitionSamples) ramp.value=target;
                }
            }
            return true;
        }

        // Explicit experiment reset: original trigger/kit reset semantics remain
        // unverified. Resetting this object does not change its configured control.
        void reset()
        {
            m_state = {};
            for(auto& ramp : m_ramps) { ramp.value=m_threshold; ramp.remaining=0; }
        }

        float process(float input, size_t channel)
        {
            if(channel >= m_state.size()) return 0;
            auto& state = m_state[channel];
            // Nonfinite inputs are outside the recovered PCM domain. This product
            // policy preserves state and returns the last finite sample.
            if(!std::isfinite(input)) return state.held;
            auto& ramp = m_ramps[channel];
            if(ramp.remaining)
            {
                ramp.value += (m_threshold-ramp.value)/ramp.remaining;
                if(--ramp.remaining == 0) ramp.value=m_threshold;
            }
            const auto threshold = rounded(ramp);
            state.phase += 16;
            if(state.phase >= threshold)
            {
                state.held = input;
                // Exactly one subtraction matters after a large control drop.
                // A modulo would destroy residual phase that later edits expose.
                state.phase -= threshold;
            }
            return state.held;
        }

        // A block of both channels in place, the same arithmetic as process() per sample (the float chain, fnaMdTrackChainFloat.h; the inputs are finite
        // saturated samples). A running control ramp takes the per-sample route. SRR 0 (threshold 16, the counter below it) passes the input straight through.
        void processBlock(float* left, float* right, const size_t frames)
        {
            float* lanes[2] = {left, right};
            for(size_t channel = 0; channel < 2; ++channel)
            {
                float* x = lanes[channel];
                auto& state = m_state[channel];
                auto& ramp = m_ramps[channel];
                if(ramp.remaining) { for(size_t n = 0; n < frames; ++n) x[n] = process(x[n], channel); continue; }
                const uint32_t threshold = rounded(ramp);
                if(threshold == 16 && state.phase < 16) { if(frames) state.held = x[frames - 1]; continue; }
                uint32_t phase = state.phase;
                float held = state.held;
                for(size_t n = 0; n < frames; ++n)
                {
                    phase += 16;
                    if(phase >= threshold) { held = x[n]; phase -= threshold; }
                    x[n] = held;
                }
                state.phase = phase;
                state.held = held;
            }
        }

        // `frames` samples of zero input in one step, bit-identical to process(0, channel) that many times (the engine's idle rest). When the held sample is
        // zero, no ramp runs and the phase is below the threshold (threshold >= 16, so each step lands in [0, threshold)), the counter is
        // (phase + 16 * frames) mod threshold; any other state takes the frame-by-frame route.
        void advanceZero(const uint32_t frames)
        {
            for(size_t channel = 0; channel < m_state.size(); ++channel)
            {
                auto& state = m_state[channel];
                auto& ramp = m_ramps[channel];
                const auto threshold = rounded(ramp);
                if(state.held == 0.0f && ramp.remaining == 0 && threshold >= 16 && state.phase < threshold)
                    { const uint32_t sum = state.phase + 16u * frames; state.phase = sum < threshold ? sum : sum % threshold; }   // frames is a block (32): no overflow
                else
                    for(uint32_t n = 0; n < frames; ++n) process(0.0f, channel);
            }
        }
        [[nodiscard]] const uint32_t* phaseAddress(size_t channel) const { return &m_state[channel].phase; }   // the engine's idle rest leaves the counter out of its state comparison
        [[nodiscard]] uint32_t threshold() const { return m_threshold; }
        [[nodiscard]] State state(size_t channel) const
        {
            return channel < m_state.size() ? m_state[channel] : State{};
        }

    private:
        uint32_t m_threshold = 16;
        std::array<State, 2> m_state{};
        // `cached` is the value `threshold` was rounded from: the rounding (std::round, a library call in WebAssembly) runs only when the ramp moved the value.
        struct Ramp { double value=16; uint32_t remaining=0; double cached=-1; uint32_t threshold=0; };
        static uint32_t rounded(Ramp& ramp)
        {
            if(ramp.value != ramp.cached) { ramp.cached = ramp.value; ramp.threshold = static_cast<uint32_t>(std::round(ramp.value)); }
            return ramp.threshold;
        }
        std::array<Ramp, 2> m_ramps{};
    };
}
