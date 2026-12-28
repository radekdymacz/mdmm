#pragma once

#include <cstddef>

#include "fnaMmFm.h"
#include "fnaTableSourceKind.h"
#include "fnaRomAlternatives.h"
#include "romTables/mmFmDecay.h"
#include "romTables/mmFmTone.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The tables of the FM+ machines (docs/MACHINES.md (FM+ machines (Monomachine) DSP review)): a generated 8192-word sine, a 24-entry operator ratio list, the TONE
// coefficients and the FM+-DYN decay factors. The sine and the ratio list are exact without any original data. The
// other two come from engine/romTables (TableSource::Original) or from FNA's closed-form approximations
// (TableSource::Fna), selectable like every other ROM-derived table (docs/PROVENANCE.md).
namespace fna::mm
{
    // The 8192-word sine the firmware generates at boot with one coefficient recurrence (47 fractional bits):
    // s[0] = 0, s[1] = round(2^47 sin(2 pi / 8192)), s[n+1] = 2 floor(c s[n] / 2^47) - s[n-1], c = round(2^47 cos(2 pi / 8192)),
    // each state clamped to 48 bits; the word is the high 24 bits (floor). Reproduces all 8192 firmware words.
    inline void generateMmSine8192(std::vector<int32_t>& wave)
    {
        constexpr uint32_t n = 8192;
        constexpr double twoPi = 6.283185307179586476925286766559;
        constexpr double scale = 140737488355328.0;   // 2^47
        wave.assign(n, 0);
        auto floorDivide = [](const int64_t value, const int64_t divisor) { return value / divisor - ((value < 0 && value % divisor != 0) ? 1 : 0); };
        // exact floor(a * b / 2^47) without a 94-bit product
        auto multiply = [&](const int64_t a, const int64_t b)
        {
            const int64_t al = int64_t(uint64_t(a) & 0xffffffULL), bl = int64_t(uint64_t(b) & 0xffffffULL);
            const int64_t ah = (a - al) / 16777216, bh = (b - bl) / 16777216;
            const int64_t cross = ah * bl + al * bh + (al * bl) / 16777216;
            return 2 * ah * bh + floorDivide(cross, 8388608);
        };
        const int64_t coefficient = std::llround(scale * std::cos(twoPi / n));
        int64_t previous = 0, current = std::llround(scale * std::sin(twoPi / n));
        wave[0] = 0;
        wave[1] = int32_t(floorDivide(current, 16777216));
        for(uint32_t i = 2; i < n; ++i)
        {
            const int64_t next = std::clamp<int64_t>(2 * multiply(coefficient, current) - previous, -140737488355328LL, 140737488355327LL);
            wave[i] = int32_t(floorDivide(next, 16777216));
            previous = current;
            current = next;
        }
    }

    class FmTableSet
    {
    public:
        // The operator frequency ratios x 0x8000: 1/2, 1, 2, 3, 4, 5, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40, 48, 56, 64, 80, 96, 112, 128.
        // Indices 24.. of the original read 0x7fffff but the knob mapping reaches 0..23 only.
        static constexpr std::array<int32_t, 24> ratioWords{0x4000, 0x8000, 0x10000, 0x18000, 0x20000, 0x28000, 0x30000, 0x40000, 0x50000, 0x60000,
            0x70000, 0x80000, 0xa0000, 0xc0000, 0xe0000, 0x100000, 0x140000, 0x180000, 0x1c0000, 0x200000, 0x280000, 0x300000, 0x380000, 0x400000};

        void prepare(const TableSource source = TableSource::Original)
        {
            generateMmSine8192(m_sine);
            m_sineF.resize(2 * m_sine.size());
            for(size_t i = 0; i < m_sine.size(); ++i)
            {
                const double v = double(m_sine[i]) / 8388608.0, next = double(m_sine[(i + 1) % m_sine.size()]) / 8388608.0;
                m_sineF[2 * i] = float(v);
                m_sineF[2 * i + 1] = float(next - v);
            }
            for(size_t i = 0; i < ratioWords.size(); ++i) m_ratio[i] = ratioWords[i];
            for(size_t i = ratioWords.size(); i < m_ratio.size(); ++i) m_ratio[i] = wordMax;
            if(source == TableSource::Original)
            {
                for(size_t i = 0; i < m_tone.size(); ++i) m_tone[i] = romTables::mmFmTone[i];
                for(size_t i = 0; i < m_decay.size(); ++i) m_decay[i] = romTables::mmFmDecay[i];
            }
            else
            {
                // both tables are words of the other Monomachine tables (docs/ROM-TABLES.md): TONE is the delay ROM's first one-pole curve (within
                // 7,900 words of the original), DYN is the envelope decay curve (all 128 words equal, the 129th is the original's guard word 1)
                for(size_t i = 0; i < m_tone.size(); ++i) m_tone[i] = romAlt::MmDelayRomWords::curve1(i);
                for(size_t i = 0; i < 128; ++i) m_decay[i] = romAlt::MmEnvelopeWords::decayWord(i);
                m_decay[128] = 1;
            }
            m_source = source;
        }
        [[nodiscard]] bool prepared() const { return !m_sine.empty(); }
        [[nodiscard]] TableSource source() const { return m_source; }
        [[nodiscard]] FmTables view() const { return {m_sine.data(), m_ratio.data(), m_tone.data(), m_decay.data(), m_sineF.data()}; }

    private:
        std::vector<int32_t> m_sine;
        std::vector<float> m_sineF;   // the float voices' interpolation pairs
        std::array<int32_t, 32> m_ratio{};
        std::array<int32_t, 128> m_tone{};
        std::array<int32_t, 129> m_decay{};
        TableSource m_source = TableSource::Original;
    };
}
