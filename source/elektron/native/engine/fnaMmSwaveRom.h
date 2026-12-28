#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include "fnaMmSwaveFloat.h"
#include "fnaMmTables.h"
#include "fnaRomAlternatives.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmPitchFine.h"
#include "romTables/mmSwaveCoefficient.h"
#include "romTables/mmSwaveEnsRatio.h"
#include "romTables/mmSwaveRatio.h"
#include "romTables/mmSwaveSmooth.h"
#include "romTables/mmSwaveStep.h"

#include <cstdint>
#include <vector>

// The table words the SWAVE family reads, addressed like the original's flat memory (docs/MACHINES.md (Machine status map) "Tables"):
// x(address) and y(address), zero outside the windows. The 8192-word sine at x 0x14a000 is every fourth word of the
// generated 32768-word sine (no ROM data); the rest are the ROM-derived tables of engine/romTables/mm*.h.
namespace fna::mm
{
    // The 8192-word sine of the Monomachine boot code, regenerated: a second-order recurrence in Q47 with the first
    // value rounded (0 differences from the original over all 8192 words). No ROM data.
    class MmSine8192
    {
    public:
        static constexpr uint32_t length = 8192;
        void prepare()
        {
            constexpr double twoPi = 6.283185307179586476925286766559;
            constexpr double scale = 140737488355328.0;
            const int64_t coefficient = std::llround(scale * std::cos(twoPi / length));
            int64_t previous = 0, current = std::llround(scale * std::sin(twoPi / length));
            m_wave.assign(length, 0);
            m_wave[1] = int32_t(current >> 24);
            for(uint32_t i = 2; i < length; ++i)
            {
                int64_t next = 2 * multiply(coefficient, current) - previous;
                next = next > 140737488355327LL ? 140737488355327LL : next < -140737488355328LL ? -140737488355328LL : next;
                m_wave[i] = int32_t(next >> 24);
                previous = current; current = next;
            }
        }
        [[nodiscard]] const int32_t* data() const { return m_wave.size() == length ? m_wave.data() : nullptr; }
    private:
        static int64_t floorDivide(const int64_t v, const int64_t d) { return v / d - (v < 0 && v % d != 0 ? 1 : 0); }
        static int64_t multiply(const int64_t a, const int64_t b)   // floor(a*b / 2^47) without a 94-bit product
        {
            const int64_t al = int64_t(uint64_t(a) & 0xffffffULL), bl = int64_t(uint64_t(b) & 0xffffffULL);
            const int64_t ah = (a - al) / 16777216, bh = (b - bl) / 16777216;
            const int64_t cross = ah * bl + al * bh + (al * bl) / 16777216;
            return 2 * ah * bh + floorDivide(cross, 8388608);
        }
        std::vector<int32_t> m_wave;
    };

    // The SWAVE-ENS interval tables (X:$101a7b..$101b7a, 256 words): the machine's 33 pitch intervals, from unison to two octaves, as period
    // ratios (row A, 2^22 times the ratio, falling) and frequency ratios (row B, 2^20 times the reciprocal, rising). They are the 25
    // equal-tempered steps 2^(-k/12), k = 0..24, and eight just ratios (3/4, 2/3, 5/8, 3/5, 5/12, 2/5, 3/8, 1/3) in falling order, each held
    // for a run of knob values (2, then 4 x 7, 3, 4 x 7, 3, 4 x 7, 3, 4 x 7, 5 = 128). The law below reproduces all 256 original words.
    struct EnsRatioTable
    {
        static constexpr uint32_t base = 0x101a7b, count = 256;
        void generate()
        {
            std::array<double, 33> ratio{};
            size_t n = 0;
            for(int k = 0; k <= 24; ++k) ratio[n++] = std::exp2(-double(k) / 12.0);
            for(const double just : {3.0 / 4.0, 2.0 / 3.0, 5.0 / 8.0, 3.0 / 5.0, 5.0 / 12.0, 2.0 / 5.0, 3.0 / 8.0, 1.0 / 3.0}) ratio[n++] = just;
            std::sort(ratio.begin(), ratio.end(), [](const double a, const double b) { return a > b; });
            constexpr std::array<uint8_t, 33> runs{2, 4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 4, 4, 4, 5};
            size_t i = 0;
            for(size_t step = 0; step < 33; ++step)
                for(uint8_t j = 0; j < runs[step]; ++j, ++i)
                {
                    m_words[i] = int32_t(std::llround(ratio[step] * 4194304.0));
                    m_words[128 + i] = int32_t(std::llround(1048576.0 / ratio[step]));
                }
        }
        void original()
        {
            const auto& t = fna::romTables::mmSwaveEnsRatio;
            for(size_t i = 0; i < m_words.size(); ++i) m_words[i] = fna::romTables::mmSwaveEnsRatioCount == m_words.size() ? t[i] : 0;
        }
        [[nodiscard]] int32_t operator[](const size_t i) const { return m_words[i]; }
    private:
        std::array<int32_t, 256> m_words{};
    };

    // The four older SWAVE tables from either source: the original words (engine/romTables/mmSwave*.h) or the independent alternatives of
    // fnaRomAlternatives.h (docs/ROM-TABLES.md): the detune ratios (exact closed form), the DC-blocker poles and the smoothing pairs (the filter ROM's
    // curves) and the band-limited step response (a Blackman-windowed sinc).
    struct SwaveTables
    {
        std::array<int32_t, 513> ratio{};
        std::array<int32_t, 1600> coefficient{};
        std::array<int32_t, 224> smooth{};
        std::array<int32_t, 517> step{};
        void prepare(const TableSource source)
        {
            if(effectiveTableSource(source) == TableSource::Original)
            {
                for(size_t i = 0; i < ratio.size(); ++i) ratio[i] = fna::romTables::mmSwaveRatio[i];
                for(size_t i = 0; i < coefficient.size(); ++i) coefficient[i] = fna::romTables::mmSwaveCoefficient[i];
                for(size_t i = 0; i < smooth.size(); ++i) smooth[i] = fna::romTables::mmSwaveSmooth[i];
                for(size_t i = 0; i < step.size(); ++i) step[i] = fna::romTables::mmSwaveStep[i];
                return;
            }
            fna::romAlt::MmSwaveWords alt;
            alt.generate();
            ratio = alt.ratio; coefficient = alt.coefficient; smooth = alt.smooth; step = alt.step;
        }
    };

    class SwaveRom
    {
    public:
        explicit SwaveRom(const MmSine8192& sine, const TableSource source = TableSource::Original) : m_sine(sine.data()), m_pitch(effectiveTableSource(source)) { prepareTables(source); }
        // The same 8192 words from any source (the Monomachine sine is one table: SineTable::data(), MmSine8192::data()).
        explicit SwaveRom(const int32_t* sine, const TableSource source = TableSource::Original) : m_sine(sine), m_pitch(effectiveTableSource(source)) { prepareTables(source); }
        [[nodiscard]] int32_t x(const uint32_t a) const
        {
            namespace t = fna::romTables;
            if(a >= t::mmPitchFineBase && a - t::mmPitchFineBase < t::mmPitchFineCount) return m_pitch[a - t::mmPitchFineBase];
            if(a >= EnsRatioTable::base && a - EnsRatioTable::base < EnsRatioTable::count) return m_ens[a - EnsRatioTable::base];
            if(a >= t::mmSwaveRatioBase && a - t::mmSwaveRatioBase < t::mmSwaveRatioCount) return m_tables.ratio[a - t::mmSwaveRatioBase];
            if(a >= t::mmSwaveCoefficientBase && a - t::mmSwaveCoefficientBase < t::mmSwaveCoefficientCount) return m_tables.coefficient[a - t::mmSwaveCoefficientBase];
            if(a >= t::mmSwaveSmoothBase && a - t::mmSwaveSmoothBase < t::mmSwaveSmoothCount) return m_tables.smooth[a - t::mmSwaveSmoothBase];
            if(a >= 0x14a000 && a < 0x14c000 && m_sine != nullptr) return m_sine[a - 0x14a000];
            return 0;
        }
        [[nodiscard]] const EnsRatioTable& ensTable() const { return m_ens; }
        // The float voices' step taps and sine (fnaMmSwaveFloat.h), built with the tables.
        [[nodiscard]] const swave::SwaveFloatTables& floatTables() const { return m_float; }
        [[nodiscard]] int32_t y(const uint32_t a) const
        {
            namespace t = fna::romTables;
            if(a >= t::mmSwaveStepBase && a - t::mmSwaveStepBase < t::mmSwaveStepCount) return m_tables.step[a - t::mmSwaveStepBase];
            return 0;
        }
    private:
        void prepareTables(const TableSource source)
        {
            if(effectiveTableSource(source) == TableSource::Original) m_ens.original(); else m_ens.generate();
            m_tables.prepare(source);
            m_float.build(*this);
        }
        const int32_t* m_sine;
        PitchIncrementTable m_pitch;
        EnsRatioTable m_ens;
        SwaveTables m_tables;
        swave::SwaveFloatTables m_float;
    };
}
