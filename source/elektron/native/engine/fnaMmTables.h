#pragma once

#include <cstddef>
// Monomachine voice tables: the original ROM tables (engine/romTables/) and independent closed-form alternatives.
// The consumers keep both switchable (owner decision 2026-10-16, docs/PROVENANCE.md).
#include "fnaMmDsp.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmPitchIncrement.h"
#include "romTables/mmSlewCurve.h"
#include <array>
#include <cmath>
#include <cstdint>

namespace fna::mm
{
    using fna::TableSource;   // one table-source switch for every table (fnaTableSourceKind.h)

    // Pitch word fraction (0..2047, 2048 steps per octave) -> phase increment before the octave shift (about 2^22 2^(i/2048)).
    class PitchIncrementTable
    {
    public:
        static constexpr size_t kSize = 2048;
        explicit PitchIncrementTable(TableSource _source)
        {
            for(size_t i = 0; i < kSize; ++i)
                m_words[i] = _source == TableSource::Original ? fna::romTables::mmPitchIncrement[i] : fnaWord(i);
        }
        int32_t operator[](size_t _i) const { return m_words[_i & (kSize - 1)]; }
        // round((2^22 - 1/2) 2^(i/2048)): 2044 of the 2048 original words.
        static int32_t fnaWord(size_t _i) { return int32_t(std::floor((4194303.5) * std::exp2(double(_i) / 2048.0) + 0.5)); }
    private:
        std::array<int32_t, kSize> m_words{};
    };

    // Glide/slew rate curve by a signed byte (-128..127): a linear ramp below zero (65536 + 7680 (i + 128)) and the exponential exp(11.219432 - 0.0703977 i)
    // above it; all 256 words equal the original (index 0 is table padding: a negative word that the voice turns into its floor value).
    class SlewCurveTable
    {
    public:
        explicit SlewCurveTable(TableSource _source)
        {
            for(int i = -128; i < 128; ++i)
                m_words[size_t(i + 128)] = _source == TableSource::Original ? fna::romTables::mmSlewCurve[size_t(i + 128)] : fnaWord(i);
        }
        int32_t operator[](int _i) const { return m_words[size_t(_i + 128)]; }
        static int32_t fnaWord(int _i)
        {
            if(_i < 0) return 65536 + 7680 * (_i + 128);
            if(_i == 0) return -74565;
            return int32_t(std::floor(std::exp(11.219432242122584 - 0.07039774496512236 * double(_i)) + 0.5));
        }
    private:
        std::array<int32_t, 256> m_words{};
    };
}
