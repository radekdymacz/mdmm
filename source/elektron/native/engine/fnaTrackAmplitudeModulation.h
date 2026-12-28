#pragma once

#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent generated-sine realization of the documented bipolar AM
    // crossfade. No original sine table or intermediate PCM24 quantization.
    class TrackAmplitudeModulationCandidate
    {
    public:
        bool configure(double rawDepth, double rawRate, uint32_t transitionSamples = 0)
        {
            const auto valid=[](double value) {
                return std::isfinite(value) && value>=0 && value<=16383 && std::floor(value)==value;
            };
            if(!valid(rawDepth) || !valid(rawRate)) return false;
            const auto depth = rawDepth/16384.;
            const auto step = static_cast<uint16_t>(rawRate)/8;
            if(depth != m_targetDepth || step != m_targetStep || transitionSamples == 0)
            {
                m_targetDepth = depth;
                m_targetStep = step;
                m_remaining = transitionSamples;
                if(!m_remaining) { m_depth = depth; m_step = step; }
            }
            updateGain();
            return true;
        }

        // Explicit experiment reset; original trigger phase policy is separate
        // evidence. Controls survive; an invalid initial phase changes nothing.
        bool reset(double phase=0)
        {
            if(!std::isfinite(phase) || phase<0 || phase>32767 || std::floor(phase)!=phase) return false;
            m_phase=phase;
            m_depth=m_targetDepth; m_step=m_targetStep; m_remaining=0;
            updateGain();
            return true;
        }

        // Both stereo lanes use this same cached gain. Call advanceFrame once
        // after processing all lanes, including frames with silence/zero depth.
        [[nodiscard]] float process(float input) const
        {
            if(!std::isfinite(input)) return 0;
            return static_cast<float>(static_cast<double>(input)*m_gain);
        }
        void advanceFrame()
        {
            const bool update = m_step != 0 || m_remaining != 0;
            m_phase += m_step;
            if(m_phase >= 32768) m_phase -= 32768;
            if(m_remaining)
            {
                m_depth += (m_targetDepth-m_depth)/m_remaining;
                m_step += (m_targetStep-m_step)/m_remaining;
                if(--m_remaining == 0) { m_depth=m_targetDepth; m_step=m_targetStep; }
            }
            if(update) updateGain();
        }

        [[nodiscard]] uint16_t phase() const { return static_cast<uint16_t>(m_phase); }
        [[nodiscard]] uint16_t step() const { return static_cast<uint16_t>(m_step); }
        [[nodiscard]] double depth() const { return m_depth; }

    private:
        void updateGain()
        {
            if(m_depth==0) { m_gain=1; return; }
            constexpr double tau=6.283185307179586476925286766559;
            m_gain=(1-m_depth)+m_depth*std::sin(tau*m_phase/32768.);
        }
        double m_depth=0, m_gain=1;
        // Fractional phase increment is used only during FNA live dezippering.
        // Default/raw analysis calls retain the original integer clock exactly.
        double m_step=0, m_phase=0, m_targetDepth=0, m_targetStep=0;
        uint32_t m_remaining=0;
    };
}
