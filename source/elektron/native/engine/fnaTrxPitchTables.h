#pragma once

#include "fnaTableSourceKind.h"
#include "fnaTrxResonator.h"
#include "romTables/trxResonatorDecay.h"
#include "romTables/trxResonatorCos.h"
#include "romTables/trxResonatorOffsetA.h"
#include "romTables/trxResonatorOffsetB.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    // The pitch-indexed resonator data shared by TRX-CH, OH, CP, CB, CY, MA and CL (docs/DSP-MD.md (TRX-CH (closed hi-hat) machine review), ROM-TABLES.md),
    // from two sources:
    //
    //   Original  the words of the original: two 128-word Q-row offset tables and the pole-angle and pole-radius tables of
    //             4096 words, compiled in from engine/romTables/trxResonator*.h (owner decision 2026-10-16; not releasable).
    //   Fna       FNA's own closed forms, generated here without any original data:
    //               w(i)   = 2 pi 20 / 44100 * 1000^(i / 2048)
    //               angle  = round(2^22.5 cos w(i)),  radius = round(2^22.5 exp(-w(i)))
    //               Q(j)   = 0.51 + 2.99 j / 127
    //               offsetA(j) = round(k log2 sqrt(1 - 1 / (4 Q^2))),  offsetB(j) = round(k log2(1 / (2 Q))),  k = 2048 / log2(1000)
    //             The offsets are exact; the angle table is 1 LSB off in 12 words and the radius table in 4 (counts pinned by
    //             the unit test).
    //
    // generate() allocates the four tables once (the Engine object stays small: it is also built on small stacks).
    class TrxPitchTables
    {
    public:
        using View = trxArith::PitchView;

        static View original()
        {
            return {romTables::trxResonatorOffsetA.data(), romTables::trxResonatorOffsetB.data(),
                    romTables::trxResonatorCos.data(), romTables::trxResonatorDecay.data()};
        }
        void generate()
        {
            m_offsetA.assign(View::rowCount, 0); m_offsetB.assign(View::rowCount, 0);
            m_angle.assign(View::spanLength, 0); m_radius.assign(View::spanLength, 0);
            constexpr double scale = 5931641.601515722;                  // 2^22.5
            constexpr double base = 6.283185307179586 * 20.0 / 44100.0;
            for(int i = 0; i < View::spanLength; ++i)
            {
                const double w = base * std::pow(1000.0, double(i + View::firstIndex) / 2048.0);
                m_angle[size_t(i)] = int32_t(std::llround(scale * std::cos(w)));
                m_radius[size_t(i)] = int32_t(std::llround(scale * std::exp(-w)));
            }
            const double k = 2048.0 / std::log2(1000.0);
            for(int j = 0; j < View::rowCount; ++j)
            {
                const double q = 0.51 + 2.99 * double(j) / 127.0;
                m_offsetA[size_t(j)] = int32_t(std::llround(k * 0.5 * std::log2(1.0 - 1.0 / (4.0 * q * q))));
                m_offsetB[size_t(j)] = int32_t(std::llround(-k * std::log2(2.0 * q)));
            }
        }
        [[nodiscard]] View fna() const
        {
            if(m_angle.empty()) return {};
            return {m_offsetA.data(), m_offsetB.data(), m_angle.data(), m_radius.data()};
        }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }

    private:
        std::vector<int32_t> m_offsetA, m_offsetB, m_angle, m_radius;
    };
}
