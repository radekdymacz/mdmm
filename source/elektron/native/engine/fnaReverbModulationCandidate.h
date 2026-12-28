#pragma once

#include "fnaGeneratedMdWave.h"

namespace fna
{
    // Original block phase reader over an independently generated waveform.
    // Caller supplies phase; prepare owns allocation. No source data is shipped.
    class ReverbModulationCandidate
    {
    public:
        static constexpr uint32_t cycleIndices = GeneratedMdWave::cycleIndices;
        static constexpr uint32_t blockFrames = 32;
        static constexpr double sampleRate = 44100.0;

        bool prepare(double rate, uint32_t initialIndex)
        {
            if(rate != sampleRate || initialIndex >= cycleIndices) return false;
            m_wave.prepare();
            m_index = initialIndex;
            m_prepared = true;
            return true;
        }
        bool reset(uint32_t initialIndex)
        {
            if(!m_prepared || initialIndex >= cycleIndices) return false;
            m_index = initialIndex;
            return true;
        }
        // Const lookup supports host preflight without consuming a phase word.
        bool wordAt(uint32_t index, int32_t& word) const { return m_wave.wordAt(index, word); }
        // Once per complete 32-frame block, including silence; never per channel.
        bool nextBlock(int32_t& word)
        {
            if(!wordAt(m_index, word)) return false;
            m_index = (m_index + blockFrames) % cycleIndices;
            return true;
        }
        uint32_t nextIndex() const { return m_index; }
    private:
        GeneratedMdWave m_wave;
        uint32_t m_index = 0;
        bool m_prepared = false;
    };
}
