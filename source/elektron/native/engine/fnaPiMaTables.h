#pragma once

#include "fnaPiMaCandidate.h"
#include "fnaTableSource.h"
#include "romTables/piMaGainDensity.h"
#include "romTables/piMaGainLength.h"
#include "romTables/piMaGrainThreshold.h"
#include "romTables/piMaResonatorAngle.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of P-I-MA (docs/DSP-MD.md (P-I-MA (granular noise-grain resonator, maracas) machine review), "Tables and provenance"): four 128-entry CPU writer tables, from two sources, and the
    // 512-entry decay table, which is the same closed form for both.
    //
    //   Original  the words of the original CPU tables, compiled in from engine/romTables/piMa*.h (owner decision 2026-10-16:
    //             match the original sound now, replace later; not releasable).
    //   Fna       FNA's own laws, generated here without any original data:
    //               threshold  round(16384 * (1 + 8/3 * (10^(i/127) - 1)))        (all 128 words equal the original)
    //               gain A/B   round(2^11.5 / sqrt(a + b i + c i^2))              (within one LSB: 6 and 9 words off by one)
    //               angle      round(-65536 cos(2 pi f_i / 44100)), f_i geometric 300.09 Hz .. 5000.03 Hz (within one LSB, 33 off by one)
    //   Decay     DT(i) = round(2^23 exp(-0.29643787191667104 exp(-12 i / 511))), exact on all 512 words of the original table.
    //
    // generate() allocates nothing. `decay()` is a function-local static filled once (warm it from a non-real-time thread).
    class PiMaFnaTables
    {
    public:
        static const std::array<int32_t, PiMaCandidate::decayLength>& decay()
        {
            static const std::array<int32_t, PiMaCandidate::decayLength> table = [] {
                std::array<int32_t, PiMaCandidate::decayLength> t{};
                for(size_t i = 0; i < t.size(); ++i) t[i] = int32_t(trxArith::decayCoefficient(uint32_t(i)));
                return t;
            }();
            return table;
        }
        static PiMaCandidate::Tables original()
        {
            return {romTables::piMaGrainThreshold.data(), romTables::piMaGainDensity.data(), romTables::piMaGainLength.data(),
                    romTables::piMaResonatorAngle.data(), decay().data()};
        }
        void generate()
        {
            for(size_t i = 0; i < PiMaCandidate::tableLength; ++i)
            {
                const double x = double(i);
                m_threshold[i] = int32_t(std::lround(16384.0 * (1.0 + 8.0 / 3.0 * (std::pow(10.0, x / 127.0) - 1.0))));
                m_gainGrains[i] = int32_t(std::lround(gain(x, 1.00040987, 0.0629966685, 0.000994237508)));
                m_gainLength[i] = int32_t(std::lround(gain(x, 1.00030993, 0.11022385, 0.00304633)));
                const double hz = 300.09309529 * std::pow(5000.03385436 / 300.09309529, x / 127.0);
                m_angle[i] = int32_t(std::lround(-65536.0 * std::cos(2.0 * 3.14159265358979323846 * hz / 44100.0)));
            }
            decay();
        }
        [[nodiscard]] PiMaCandidate::Tables fna() const
        {
            return {m_threshold.data(), m_gainGrains.data(), m_gainLength.data(), m_angle.data(), decay().data()};
        }
        [[nodiscard]] PiMaCandidate::Tables view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // The tables a host uses when it converts knobs without an engine at hand (the original, the default source).
        static PiMaCandidate::Tables defaultTables() { if constexpr(romTablesCompiled) return original(); else return generatedTables<PiMaFnaTables>().fna(); }

    private:
        static double gain(double i, double a, double b, double c) { return 2896.30937608 / std::sqrt(a + b * i + c * i * i); }

        std::array<int32_t, PiMaCandidate::tableLength> m_threshold{}, m_gainGrains{}, m_gainLength{}, m_angle{};
    };

    // FNA's default P-I-MA controls: the default knobs through the default (original) tables.
    inline PiMaCandidate::Controls defaultPiMaControls()
    {
        PiMaCandidate::Controls controls;
        PiMaCandidate::fromKnobs(PiMaCandidate::defaultKnobs(), PiMaFnaTables::defaultTables(), controls);
        return controls;
    }
}
