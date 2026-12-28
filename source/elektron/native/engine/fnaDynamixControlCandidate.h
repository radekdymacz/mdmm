#pragma once

#include "fnaTableSourceKind.h"
#include "romTables/dynamixAttack.h"
#include "romTables/dynamixGain.h"
#include "romTables/dynamixRelease.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Original Dynamix CPU writer arithmetic with attack/release/gain lookups from the original
    // tables (default of the live map) or independently inferred, fully compared analytical
    // generators (TableSource::Fna). The sidechain HP coefficient is the original filter table T
    // read at 255 - floor(HP word / 64) (LiveReturnsMap); the caller supplies the raw word.
    // This isolated candidate does not enable audio.
    // See docs/DSP-MD.md (Dynamix control conversion: original CPU evidence) for evidence and unresolved DSP gates.
    class DynamixControlCandidate
    {
    public:
        static constexpr uint32_t maximumEffectiveWord = 127 * 128;
        static constexpr uint32_t maximumPositiveWord = 0x7fffff;
        // ATCK, REL, TRHD, RTIO, KNEE, HP, OUTG, MIX; HP is validated but
        // deliberately NOT converted. The explicit coefficient replaces it.
        using EffectiveWords = std::array<uint32_t, 8>;
        using Controls = std::array<uint32_t, 11>;
        enum Field : unsigned
        {
            Attack, Release, Makeup, SidechainHighpass, DryBlend,
            Low, High, KneeOffset, KneeSlope, UpperOffset, UpperSlope
        };

        // The attack, release and gain lookups come from the original tables (TableSource::Original,
        // engine/romTables/dynamix*.h) or from the inferred analytical laws (TableSource::Fna, default).
        static bool fromEffectiveWords(const EffectiveWords& words, uint32_t rawSidechainHighpass,
                                       Controls& out, const TableSource source = TableSource::Fna)
        {
            for(auto word : words)
                if(word > maximumEffectiveWord) return false;
            if(rawSidechainHighpass > maximumPositiveWord) return false;
            const auto gain = [source](const uint32_t index) {
                return source == TableSource::Original ? uint32_t(romTables::dynamixGain[index]) : generatedGain(index); };
            const auto timeCoefficient = [source](const uint32_t index, const bool release) {
                return source == TableSource::Original
                    ? uint32_t(release ? romTables::dynamixRelease[index] : romTables::dynamixAttack[index])
                    : generatedTime(index, release ? 44.1 : 4.41); };
            const int64_t maximum = maximumPositiveWord;
            const int64_t threshold = gain(words[2] / 256);
            const int64_t ratio = int64_t(words[3]) * words[3] / 2097152 + 1;
            const int64_t knee = words[4] / 128 + 42;
            const int64_t low = threshold - threshold * knee / 256;
            const int64_t high = threshold + (maximum - threshold) * knee / 1024;
            const int64_t upperSlope = maximum / ratio;
            const int64_t upperOffset = threshold - threshold / ratio;
            const int64_t numerator = ((high / 4096) * (upperSlope / 2048) + upperOffset - low) * 256;
            const int64_t divisor = (high - low) / 256;
            const int64_t kneeSlope = (numerator / divisor) * 128;
            const int64_t kneeOffset = low - (kneeSlope / 2048) * (low / 4096);
            // Preserve raw DSP words: a boundary knee slope can exceed positive
            // signed Q23. Generic clamping here changes the original writer.
            out = {timeCoefficient(words[0] / 128, false), timeCoefficient(words[1] / 128, true),
                   gain(words[6] / 128), rawSidechainHighpass, words[7] * 512,
                   uint32_t(low), uint32_t(high), uint32_t(kneeOffset), uint32_t(kneeSlope),
                   uint32_t(upperOffset), uint32_t(upperSlope)};
            return true;
        }

        // Nominal words only. Original rising controls can settle three units
        // lower, crossing lookup-index boundaries. No original clock is modeled.
        static bool fromKnobs(const std::array<double, 8>& knobs, uint32_t rawSidechainHighpass,
                              Controls& out, const TableSource source = TableSource::Fna)
        {
            EffectiveWords words{};
            for(unsigned i = 0; i < words.size(); ++i)
            {
                if(!std::isfinite(knobs[i]) || knobs[i] < 0 || knobs[i] > 127 ||
                   std::floor(knobs[i]) != knobs[i]) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, rawSidechainHighpass, out, source);
        }

    private:
        static uint32_t generatedTime(uint32_t index, double scale)
        {
            const double exponent = std::log(10.0) / (scale * std::pow(1000.0, index / 127.0));
            return uint32_t(std::round(maximumPositiveWord * -std::expm1(-exponent)));
        }
        static uint32_t generatedGain(uint32_t index)
        {
            return uint32_t(std::round(maximumPositiveWord * std::exp2(7.0 * (index / 127.0 - 1.0))));
        }
    };
}
