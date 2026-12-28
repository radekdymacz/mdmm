#pragma once

#include "fnaTableSourceKind.h"
#include "romTables/gateDuration.h"
#include "romTables/gateLevel.h"

#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent stationary GateBox control preparation. CPU writer arithmetic
    // is recovered; the lookups come from the original maps (TableSource::Original)
    // or from mathematical generators that are inferred, not recovered original
    // generation code (TableSource::Fna, the default of these functions). See
    // MD-REVERB-REMAINING-CONTROLS.md. No smoothing/scheduler model or live effect activation.
    class ReverbRemainingControlCandidate
    {
    public:
        static constexpr uint32_t maximumEffectiveWord = 127 * 128;
        static constexpr uint32_t infiniteGate = 0x7fffff;

        // Actual smoothed CPU word, including non-knob-aligned settling residuals.
        // The writer's strict comparison makes 16240 finite and 16241 infinite.
        static bool gateFromEffectiveWord(uint32_t current, uint32_t& output,
                                          const TableSource source = TableSource::Fna)
        {
            if(current > maximumEffectiveWord) return false;
            if(current > 16240) { output = infiniteGate; return true; }
            const uint32_t index = current / 32;
            const uint32_t mantissa = source == TableSource::Original
                ? uint32_t(romTables::gateDuration[index % 128])
                : uint32_t(std::round(2048.0 * std::exp2((index % 128) / 127.5)));
            const uint32_t duration = mantissa >> (5 - index / 128);
            output = uint32_t(uint64_t(44100) * duration / 32768);
            return true;
        }

        // Partial level domain only. Index zero is observed silence; indices
        // 2..127 match the inferred exponential. Index 1's original value is
        // unexplained and is rejected rather than replaced with a correction.
        // TableSource::Original reads the original map A[0..127] (index 1 included: 5) and has no
        // partial domain.
        static bool levelFromEffectiveWord(uint32_t current, uint32_t& output,
                                           const TableSource source = TableSource::Fna)
        {
            if(current > maximumEffectiveWord) return false;
            const uint32_t index = current / 128;
            if(source == TableSource::Original) { output = uint32_t(romTables::gateLevel[index]) * 128; return true; }
            if(index == 1) return false;
            const uint32_t gain = index == 0 ? 0 :
                uint32_t(std::round(65535.0 * std::exp(9.0 * (index / 127.0 - 1.0))));
            output = gain * 128;
            return true;
        }

        // Nominal targets only: original smoothing history may leave different
        // effective words. Fractional or out-of-range knob requests are rejected.
        static bool gateFromKnob(double knob, uint32_t& output, const TableSource source = TableSource::Fna)
        {
            uint32_t current;
            return knobWord(knob, current) && gateFromEffectiveWord(current, output, source);
        }
        static bool levelFromKnob(double knob, uint32_t& output, const TableSource source = TableSource::Fna)
        {
            uint32_t current;
            return knobWord(knob, current) && levelFromEffectiveWord(current, output, source);
        }

    private:
        static bool knobWord(double knob, uint32_t& current)
        {
            if(!std::isfinite(knob) || knob < 0 || knob > 127 || std::floor(knob) != knob) return false;
            current = uint32_t(knob) * 128;
            return true;
        }
    };
}
