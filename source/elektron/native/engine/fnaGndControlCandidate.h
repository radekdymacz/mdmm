#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Stationary GND-SN control conversion. The CPU writer operations are recovered;
    // the two mathematical lookup generators are independently inferred and
    // exhaustively compared, NOT a recovered original generator implementation.
    // See docs/DSP-MD.md (GND-SN source controls: original CPU conversion gate). No firmware lookup data is stored here.
    // This preparation/control-rate candidate does not enable the live renderer.
    class GndControlCandidate
    {
    public:
        static constexpr uint32_t maximumEffectiveWord = 127 * 128;
        static constexpr double referenceRate = 44100.0;
        static constexpr double coefficientScale = 8388608.0;
        using EffectiveWords = std::array<uint32_t, 4>; // PTCH, DEC, RAMP, RDEC
        struct Raw
        {
            uint32_t pitch = 0, decay = 0, ramp = 0, rampDecay = 0;
        };
        struct Physical
        {
            double baseHz = 0, amplitudeTauSeconds = 0, rampHz = 0, rampTauSeconds = 0;
        };
        struct Mapping
        {
            Raw raw{};
            Physical physical{};
        };

        // Actual unsigned effective CPU words, including observed settling
        // residuals. This does not reproduce CPU smoothing or publication timing.
        // Validation is atomic: an invalid request leaves out unchanged.
        static bool fromEffectiveWords(const EffectiveWords& words, Mapping& out)
        {
            for(auto word : words)
                if(word > maximumEffectiveWord) return false;
            const auto pitchIndex = words[0] / 16;
            Mapping next;
            next.raw.pitch = pitchCoefficient(pitchIndex % 128) << (pitchIndex / 128);
            next.raw.decay = decayCoefficient(words[1] / 32);
            next.raw.ramp = uint32_t(uint64_t(words[2]) * words[2] / 128);
            next.raw.rampDecay = decayCoefficient(words[3] / 32);
            next.physical.baseHz = referenceRate * next.raw.pitch / 2097152.0;
            next.physical.rampHz = referenceRate * next.raw.ramp / 2097152.0;
            next.physical.amplitudeTauSeconds = -1.0 / (referenceRate * std::log(next.raw.decay / coefficientScale));
            next.physical.rampTauSeconds = -32.0 / (referenceRate * std::log(next.raw.rampDecay / coefficientScale));
            out = next;
            return true;
        }

        // Nominal triggered controls. Historical settled controls can be three
        // CPU units below this target and must use fromEffectiveWords instead.
        static bool fromKnobs(const std::array<double, 4>& knobs, Mapping& out)
        {
            EffectiveWords words{};
            for(unsigned i = 0; i < words.size(); ++i)
            {
                if(!std::isfinite(knobs[i]) || knobs[i] < 0 || knobs[i] > 127 ||
                   std::floor(knobs[i]) != knobs[i]) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out);
        }

        // The shared DEC/RDEC lookup law for one effective 14-bit word (0..16383,
        // lookup index word/32), used by GND-SIN and GND-NS. Same inferred
        // analytic candidate as fromEffectiveWords; larger words return 0.
        static uint32_t decayCoefficientForWord(uint32_t word)
        {
            return word > 16383 ? 0 : decayCoefficient(word / 32);
        }

        // The writer's PTCH and RAMP laws for one effective 14-bit word, over the whole
        // domain the CPU writer accepts (0..16383, checked against all 16,384 writer
        // outputs, docs/DSP-MD.md (GND-SN gate depth: the writer over every word, and a randomised isolated source gate (review record))); words above 16383 return 0.
        static uint32_t pitchCoefficientForWord(uint32_t word)
        {
            if(word > 16383) return 0;
            const auto index = word / 16;
            return pitchCoefficient(index % 128) << (index / 128);
        }
        static uint32_t rampCoefficientForWord(uint32_t word)
        {
            return word > 16383 ? 0 : uint32_t(uint64_t(word) * word / 128);
        }

    private:
        static uint32_t pitchCoefficient(uint32_t index)
        {
            return uint32_t(std::round(2048.0 * std::exp2(index / 127.5)));
        }
        static uint32_t decayCoefficient(uint32_t index)
        {
            // Inferred coefficient midpoint, constrained by original observations;
            // do not claim this decimal constant was recovered from original code.
            constexpr double inferredC = 0.29643787191667104;
            return uint32_t(std::round(coefficientScale * std::exp(-inferredC * std::exp(-12.0 * index / 511.0))));
        }
    };
}
