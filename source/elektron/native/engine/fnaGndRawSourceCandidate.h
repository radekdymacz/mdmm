#pragma once

#include "fnaGeneratedMdWave.h"
#include "fnaGndControlCandidate.h"
#include <array>
#include <cstdint>

namespace fna
{
    // Original-derived block source arithmetic; no original assets or renderer
    // code. Raw controls apply at block boundaries. See MD-GND-RAW-SOURCE.md.
    class GndRawSourceCandidate
    {
    public:
        using Raw = GndControlCandidate::Raw;
        using Block = std::array<float, 32>;
        struct State
        {
            uint64_t phase = 0;     // cell index plus 24 fractional bits
            uint64_t amplitude = 0; // nonnegative Q47
            uint32_t ramp = 0;      // nonnegative Q23
        };
        static constexpr uint32_t maximumControl = 0x7fffff;
        static bool validControls(const Raw& raw)
        {
            return raw.pitch <= 0x7fffff && raw.decay <= 0x7fffff &&
                   raw.ramp <= 0x7fffff && raw.rampDecay <= 0x7fffff;
        }
        // No allocation. Invalid preparation leaves controls and state untouched.
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {}; m_controls = {}; m_prepared = true;
            return true;
        }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        bool reset()
        {
            if(!m_prepared) return false;
            m_state = {};
            return true;
        }
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state = {0, uint64_t(0x7ffff8) << 24, 0x7ffff8};
            return true;
        }
        State state() const { return m_state; }
        // Seed a running source (research gates and tests): the state a block
        // boundary of the original leaves. Rejected unless prepared and in the
        // domain the original keeps: phase below 2^48 (two 24-bit words), amplitude
        // a nonnegative Q47 (below 2^47) and ramp a nonnegative Q23. Atomic.
        bool setState(const State& state)
        {
            if(!m_prepared || state.phase >= (uint64_t(1) << 48) ||
               state.amplitude >= (uint64_t(1) << 47) || state.ramp > maximumControl) return false;
            m_state = state;
            return true;
        }
        // Wave is supplied per call so value-copied owners retain no stale pointer.
        // Failure leaves both state and caller output unchanged. No allocation.
        bool processBlock(const GeneratedMdWave& wave, Block& output)
        {
            int32_t word = 0;
            if(!m_prepared || !wave.wordAt(0, word)) return false;
            auto state = m_state;
            const uint64_t increment = (uint64_t(m_controls.pitch) * 16777216 +
                2 * uint64_t(m_controls.ramp) * state.ramp) / 64;
            const auto nextRamp = uint32_t(uint64_t(m_controls.rampDecay) * state.ramp / 8388608);
            Block next{};
            for(auto& sample : next)
            {
                state.phase %= uint64_t(32768) << 24;
                if(!wave.wordAt(uint32_t(state.phase >> 24), word)) return false;
                const int32_t quarter = int32_t(floorDivide(word, 4));
                sample = float(floorDivide(multiply48(state.amplitude, quarter), 16777216)) / 8388608.0f;
                state.phase += increment;
                state.amplitude = uint64_t(multiply48(state.amplitude, int32_t(m_controls.decay)));
            }
            state.ramp = nextRamp;
            m_state = state;
            output = next;
            return true;
        }
    private:
        static int64_t floorDivide(int64_t value, int64_t divisor)
        {
            return value / divisor - (value < 0 && value % divisor != 0);
        }
        // floor(gain * coefficient / 2^23), without a 71-bit intermediate.
        // gain is bounded nonnegative Q47; coefficient is signed Q23. The split
        // products and result fit int64. Output then takes its signed high24.
        static int64_t multiply48(uint64_t gain, int32_t coefficient)
        {
            return 2 * int64_t(gain >> 24) * coefficient +
                floorDivide(int64_t(gain & 0xffffff) * coefficient, 8388608);
        }
        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
