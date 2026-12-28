#pragma once

#include "fnaInpCandidate.h"
#include "fnaTableSource.h"
#include "romTables/inpCoefA.h"
#include "romTables/inpCoefB.h"
#include "romTables/inpFilterAttack.h"
#include "romTables/inpFilterDecay.h"
#include "romTables/inpOffsetA.h"
#include "romTables/inpOffsetB.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of the INP machines (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review), "Tables and provenance"), from two sources:
    //
    //   Original  the words of the original firmware, compiled in from engine/romTables/inp*.h (owner decision 2026-10-16:
    //             match the original sound now, replace later; not releasable).
    //   Fna       FNA's own closed forms, generated here without any original data:
    //               offsets    A  round(k log2 sqrt(1 - 1/(4 Q^2)))   B  round(k log2(1 / (2 Q)))
    //                          Q = 0.51 + 2.99 j / 127 (j = resonance word), k = 2048 / log2(1000)   (all 128 words of each equal)
    //               coef A     round(2^22.5 cos w_i)      B  round(2^22.5 exp(-w_i)),   w_i = 2 pi 20 / 44100 * 1000^(i / 2048)
    //                          (A: 7 words and B: 3 words of the used ranges are one LSB off)
    //               attack/fall  min(2^23 - 1, round(2^23 exp(-12 (i - 1037.46369706) / 511)))   (every word equal)
    //   Decay     DT(i) = round(2^23 exp(-0.29643787191667104 exp(-12 i / 511))), i = 0..511, exact; shared by both sources.
    //
    // generate() allocates nothing. `decay()` is a function-local static filled once (warm it from a non-real-time thread).
    class InpFnaTables
    {
    public:
        static const std::array<int32_t, InpCandidate::decayCount>& decay()
        {
            static const std::array<int32_t, InpCandidate::decayCount> table = [] {
                std::array<int32_t, InpCandidate::decayCount> t{};
                for(size_t i = 0; i < t.size(); ++i) t[i] = int32_t(trxArith::decayCoefficient(uint32_t(i)));
                return t;
            }();
            return table;
        }
        static InpCandidate::Tables original()
        {
            return {decay().data(), romTables::inpFilterAttack.data(), romTables::inpFilterDecay.data(), romTables::inpOffsetA.data(),
                    romTables::inpOffsetB.data(), romTables::inpCoefA.data(), romTables::inpCoefB.data()};
        }
        void generate()
        {
            for(size_t i = 0; i < InpCandidate::filterAttackCount; ++i)
            {
                m_filterAttack[i] = fall(InpCandidate::filterAttackFirst + i);
                m_filterDecay[i] = fall(InpCandidate::filterDecayFirst + i);
            }
            const double k = 2048.0 / std::log2(1000.0);
            for(size_t j = 0; j < InpCandidate::offsetCount; ++j)
            {
                const double q = 0.51 + 2.99 * double(j) / 127.0;
                m_offsetA[j] = int32_t(std::lround(k * std::log2(std::sqrt(1.0 - 1.0 / (4.0 * q * q)))));
                m_offsetB[j] = int32_t(std::lround(k * std::log2(1.0 / (2.0 * q))));
            }
            for(size_t n = 0; n < InpCandidate::coefACount; ++n) m_coefA[n] = int32_t(std::lround(scale * std::cos(angle(int(n) + InpCandidate::coefAFirst))));
            for(size_t n = 0; n < InpCandidate::coefBCount; ++n) m_coefB[n] = int32_t(std::lround(scale * std::exp(-angle(int(n) + InpCandidate::coefBFirst))));
            decay();
        }
        [[nodiscard]] InpCandidate::Tables fna() const
        {
            return {decay().data(), m_filterAttack.data(), m_filterDecay.data(), m_offsetA.data(), m_offsetB.data(), m_coefA.data(), m_coefB.data()};
        }
        [[nodiscard]] InpCandidate::Tables view(const TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // The tables a host uses when it converts knobs without an engine at hand (the original, the default source).
        static InpCandidate::Tables defaultTables() { if constexpr(romTablesCompiled) return original(); else return generatedTables<InpFnaTables>().fna(); }

    private:
        static constexpr double scale = 5931641.601515722;   // 2^22.5
        static double angle(const int index)
        {
            return 2.0 * 3.14159265358979323846 * 20.0 / 44100.0 * std::pow(1000.0, double(index) / 2048.0);
        }
        // The CPU decay table beyond index 1024: a decreasing exponential that saturates at the top of the 24-bit range.
        static int32_t fall(const size_t index)
        {
            const double v = 8388608.0 * std::exp(-12.0 * (double(index) - 1037.46369706) / 511.0);
            return v >= 8388607.0 ? 8388607 : int32_t(std::lround(v));
        }

        std::array<int32_t, InpCandidate::filterAttackCount> m_filterAttack{};
        std::array<int32_t, InpCandidate::filterDecayCount> m_filterDecay{};
        std::array<int32_t, InpCandidate::offsetCount> m_offsetA{}, m_offsetB{};
        std::array<int32_t, InpCandidate::coefACount> m_coefA{};
        std::array<int32_t, InpCandidate::coefBCount> m_coefB{};
    };

    // FNA's default INP controls: the default knobs of a kind through the default (original) tables.
    inline InpCandidate::Controls defaultInpControls(const InpCandidate::Kind kind)
    {
        InpCandidate::Controls controls;
        InpCandidate::fromKnobs(kind, InpCandidate::defaultKnobs(kind), InpFnaTables::defaultTables(), controls);
        return controls;
    }
    inline std::array<InpCandidate::Controls, InpCandidate::kindCount> defaultInpControlSets()
    {
        return {defaultInpControls(InpCandidate::Kind::Gate), defaultInpControls(InpCandidate::Kind::Filter),
                defaultInpControls(InpCandidate::Kind::Envelope)};
    }
}
