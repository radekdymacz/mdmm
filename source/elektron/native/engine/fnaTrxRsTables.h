#pragma once

#include "fnaTableSource.h"
#include "fnaTrxRsCandidate.h"
#include "romTables/trxRsResonator.h"
#include "romTables/trxRsWindow.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of TRX-RS, from two sources (docs/DSP-MD.md (TRX-RS (analogue-model rim shot) machine review), "Tables and provenance"):
    //
    //   Original  the 768-word burst and the two resonator coefficient words, compiled in from engine/romTables/
    //             trxRsWindow.h and trxRsResonator.h (owner decision 2026-10-16: match the original sound now, replace
    //             later; not releasable).
    //   Fna       FNA's own data, generated here without any original data:
    //             - coefficients: the closed form of the pitch-indexed tables of the sibling machine (pole angle
    //               phi = f0 * 2^(i/k), c1 = 2^22.5 cos(phi), c2 = 2^22.5 exp(-phi/Q), see fnaTrxSdTables.h) at the two
    //               table positions the trigger constants select; both words equal the original's exactly;
    //             - burst: a designed noise burst (integer arithmetic only: 32-bit LCG, one high-pass pole, three
    //               low-pass poles, a smoothstep attack and a seven-segment exponential envelope), set from the
    //               published summary statistics of the original (peak 0.9996, rms per 96-sample slice 0.39, 0.41,
    //               0.36, 0.28, 0.20, 0.12, 0.065, 0.039, 37 zero crossings, centroid 1.43 kHz, power in five octave
    //               bands). Its statistics are listed in the test; the burst is not the original crack.
    //
    // generate() allocates nothing. The burst is integer arithmetic only, so it is bit-identical on every platform;
    // the two coefficients use libm and are pinned (exactly) by the unit test.
    class TrxRsFnaTables
    {
    public:
        struct View { const int32_t* window = nullptr; const int32_t* resonator = nullptr; };

        static View original() { return {romTables::trxRsWindow.data(), romTables::trxRsResonator.data()}; }
        void generate()
        {
            generateWindow();
            constexpr double f0 = 8.92024419e-02, k = 205.503143, q = 6.93138973, scale = 5931641.601515722;   // 2^22.5
            const double phiC1 = f0 * std::exp2(double(33 - 0x400) / k), phiC2 = f0 * std::exp2(double(1083 - 0x400) / k);
            m_resonator[0] = int32_t(std::lround(scale * std::cos(phiC1)));
            m_resonator[1] = int32_t(std::lround(scale * std::exp(-phiC2 / q)));
        }
        [[nodiscard]] View fna() const { return {m_window.data(), m_resonator.data()}; }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }

    private:
        void generateWindow()
        {
            constexpr int64_t level0 = 7054235800ll;   // Q30 start level, includes the peak normalisation
            constexpr int64_t factors[7] = {1071674571, 1069868138, 1073507094, 1068017950, 1067424783, 1065821218, 1071805638};
            constexpr int64_t highpass = 31130, low1 = 7082, low2 = 4549, low3 = 17043;   // Q15 coefficients
            constexpr int64_t attack = 60;
            uint32_t seed = 1538;
            int64_t hp = 0, previous = 0, a = 0, b = 0, c = 0, level = level0;
            for(int64_t n = 0; n < int64_t(TrxRsCandidate::windowLength); ++n)
            {
                seed = seed * 1664525u + 1013904223u;
                const int64_t x = int64_t(seed >> 8) - (int64_t(1) << 23);
                hp = (highpass * (hp + x - previous)) >> 15;
                previous = x;
                a += (low1 * (hp - a)) >> 15;
                b += (low2 * (a - b)) >> 15;
                c += (low3 * (b - c)) >> 15;
                int64_t ramp = 32768;
                if(n < attack)
                {
                    const int64_t t = (n * 32768) / attack, t2 = (t * t) >> 15;
                    ramp = (t2 * (3 * 32768 - 2 * t)) >> 15;
                }
                const int64_t v = (((c * level) >> 30) * ramp) >> 15;
                m_window[size_t(n)] = int32_t(v > 0x7fffff ? 0x7fffff : v < -0x7fffff ? -0x7fffff : v);
                if(n >= 48 && n < 48 + 96 * 7) level = (level * factors[(n - 48) / 96]) >> 30;   // seven exponential segments of 96 samples
            }
        }

        std::array<int32_t, TrxRsCandidate::windowLength> m_window{};
        std::array<int32_t, 2> m_resonator{};
    };
}
