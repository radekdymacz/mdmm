#pragma once

#include "fnaGeneratedMdWave.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace fna
{
    // Independently implemented AM audio/control contract. Uses the shared
    // generated waveform, never firmware/table assets. Current phase is read
    // before advancing; wet PCM24 is quantized before mixing with the dry input.
    class TrackAmAudioCandidate
    {
    public:
        using Audio = std::array<int32_t, 32>;
        struct State { uint32_t phase = 0; };

        bool configure(uint32_t rawDepth, uint32_t rawRate)
        {
            if(rawDepth > 16383 || rawRate > 16383) return false;
            m_depth = int64_t(rawDepth) * 512;
            m_step = rawRate / 8;
            m_configured = true;
            return true;
        }
        // The phase after `frames` more samples, without computing them (the output of an all-zero input is zero whatever the phase, M52).
        void advance(uint32_t frames) { m_state.phase = (m_state.phase + m_step * frames) & 32767u; }
        const State& state() const { return m_state; }
        // The float chain (fnaMdTrackChainFloat.h) reads the configured depth (Q23 units) and step and advances the phase itself.
        int64_t depthWord() const { return m_depth; }
        uint32_t step() const { return m_step; }
        bool configured() const { return m_configured; }
        void reset() { m_state = {}; }
        bool setState(const State& state)
        {
            if(state.phase >= 32768) return false;
            m_state = state;
            return true;
        }

        // Requires a prepared shared wave. Admission is atomic and exact in-place
        // processing is supported. This method allocates nothing and calls no
        // transcendental functions; prepare the shared wave outside rendering.
        bool processBlock(const GeneratedMdWave& wave, const Audio& input, Audio& output)
        {
            if(!m_configured) return false;
            for(auto sample : input) if(sample < -scale || sample >= scale) return false;
            int32_t waveWord = 0;
            if(!wave.wordAt(0, waveWord)) return false;
            auto next = m_state;
            Audio result{};
            for(unsigned n = 0; n < input.size(); ++n)
            {
                if(!wave.wordAt(next.phase, waveWord)) return false;
                const auto wet = sampleWord(2 * int64_t(waveWord) * input[n]);
                result[n] = sampleWord(2 * (scale - m_depth) * input[n] + 2 * m_depth * wet);
                next.phase = (next.phase + m_step) & 32767u;
            }
            output = result;
            m_state = next;
            return true;
        }

    private:
        static constexpr int64_t scale = int64_t(1) << 23;
        static constexpr int64_t fractionScale = int64_t(1) << 24;
        static int32_t sampleWord(int64_t accumulator)
        {
            const auto whole = accumulator >> 24;   // arithmetic shift = floor(accumulator / 2^24) (M52)
            return static_cast<int32_t>(std::clamp(whole, -scale, scale - 1));
        }
        // Both products and their crossfade sum remain below 2^48 for the
        // admitted PCM/control domain, safely within the int64 accumulator.
        State m_state;
        int64_t m_depth = 0;
        uint32_t m_step = 0;
        bool m_configured = false;
    };
}
