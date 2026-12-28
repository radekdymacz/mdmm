#pragma once

#include "fnaTableSource.h"
#include "fnaTrxXtCandidate.h"
#include "romTables/trxXcWindow.h"
#include "romTables/trxXtWindow.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of TRX-XT and TRX-XC, from two sources (docs/DSP-MD.md (TRX-XT (analogue-model tom / kick) machine review) and MD-TRX-XC.md, "Tables and provenance"):
    //
    //   Original  the 64 words of the XT start pulse and the 32 words of the XC start pulse, compiled in from
    //             engine/romTables/trxXtWindow.h and trxXcWindow.h (owner decision 2026-10-16: match the original sound
    //             now, replace later; not releasable).
    //   Fna       FNA's own pulses, generated here without any original data: a unit impulse after a few samples of
    //             delay through two identical one-pole low-passes (a critically damped second-order pulse, integer
    //             arithmetic only), scaled to the original pulse's measured peak. XT: delay 7 samples, fitted to the
    //             published statistics of the original (peak 0.758 at sample 20, area 26, centroid 28.7, tail time
    //             constant about 12 samples). XC: delay 4 samples, 16-bit samples (peak 0.977 at sample 10, area 17.7,
    //             centroid 14.8, tail time constant about 7.4 samples).
    //
    // generate() allocates nothing and is bit-identical on every platform.
    class TrxXtFnaTables
    {
    public:
        struct View { const int32_t* window = nullptr; const int32_t* windowXc = nullptr; };

        static View original() { return {romTables::trxXtWindow.data(), romTables::trxXcWindow.data()}; }
        void generate()
        {
            pulse(m_window.data(), TrxXtCandidate::windowLength, 7, 4680, 59714939920ll, false);
            pulse(m_windowXc.data(), TrxXtCandidate::windowLengthXc, 4, 8580, 40578553256ll, true);
        }
        [[nodiscard]] View fna() const { return {m_window.data(), m_windowXc.data()}; }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }

        // One designed pulse: two cascaded one-pole low-passes (coefficient cq / 65536) on an impulse of height
        // `amplitude` (units of 2^-31 of full scale) at sample `delay`; optionally rounded to 16-bit samples.
        static void pulse(int32_t* out, size_t length, size_t delay, int64_t cq, int64_t amplitude, bool sixteenBit)
        {
            int64_t a1 = 0, a2 = 0;
            for(size_t n = 0; n < length; ++n)
            {
                const int64_t u = n == delay ? amplitude : 0;
                a1 += ((u - a1) * cq) >> 16;
                a2 += ((a1 - a2) * cq) >> 16;
                int64_t v = (a2 + 128) >> 8;
                if(sixteenBit) v = ((v + 128) >> 8) << 8;
                out[n] = int32_t(v > 0x7fff00 ? 0x7fff00 : v < -0x7fff00 ? -0x7fff00 : v);
            }
        }

    private:
        std::array<int32_t, TrxXtCandidate::windowLength> m_window{};
        std::array<int32_t, TrxXtCandidate::windowLengthXc> m_windowXc{};
    };
}
