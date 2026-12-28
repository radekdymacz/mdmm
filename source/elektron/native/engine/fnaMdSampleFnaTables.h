#pragma once

#include "fnaMdSamplePlayer.h"
#include "fnaTableSourceKind.h"
#include "romTables/mdSampleBrr.h"
#include "romTables/mdSampleExpand.h"
#include "romTables/mdSampleFilters.h"
#include "romTables/mdSampleInterp.h"
#include "romTables/mdSampleLaw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of the sample player from two sources (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record), "Tables and provenance"):
    //
    //   Original  the five tables compiled in from engine/romTables/ (owner decision 2026-10-16: match the original sound
    //             now, replace later; a build that contains them is not releasable).
    //   Fna       FNA's own data, generated here from closed forms and designs without any original data:
    //             law T        an A-law curve (A = 36.856, slope 1/2 below the knee) with the small-signal values by rule; one code
    //                          off the original on about 3 % of the logarithmic region (measured in the unit test)
    //             expand E     the A-law expansion with A = 36.856 (linear to y = 1 / (1 + ln A), exponential above): all 4,096 words equal the original
    //             recorder     the 512-word log mantissa table 2^23 (log2(1 + i/512) - 1): exact
    //             brr          TB[i] = round(22712.3515 log2(i + 1)): exact on all 128 entries
    //             interp       7 taps x 224 phases of a lowpass sinc (cutoff 0.953) in a Blackman window of half-width 4.78 taps, re-centred on the
    //                          nearest tap and normalised per phase to the original's DC gain -0.62106; three fitted numbers, rms 0.0022 per
    //                          coefficient (0.10 for the earlier plain Kaiser sinc), frequency response within about 0.3 dB (measured in the unit test)
    //             filters      the decimator FIR as a Kaiser-windowed ideal half-band scaled by 0.6238 (fits the original taps to
    //                          0.0006 rms) and the two all-pass coefficients of the half-band pair, fitted to four decimals (0.5846, 0.1380)
    class MdSampleFnaTables
    {
    public:
        static constexpr size_t lawCount = 65536, expandCount = 4608, interpCount = 1568, brrCount = 128, filterCount = 10;

        [[nodiscard]] static MdSampleTables original()
        {
            MdSampleTables t;
            t.law = romTables::mdSampleLaw.data(); t.expand = romTables::mdSampleExpand.data(); t.interp = romTables::mdSampleInterp.data();
            t.brr = romTables::mdSampleBrr.data(); t.filters = romTables::mdSampleFilters.data();
            return t;
        }

        void generate()
        {
            constexpr double pi = 3.14159265358979323846;
            const double A = 36.8561882918, lnA = std::log(A), norm = 1.0 + lnA;

            // law T: unsigned 16-bit PCM -> code
            for(size_t i = 0; i < lawCount; ++i)
            {
                const int s = int(int16_t(uint16_t(i)));
                const int a = std::abs(s);
                int v;
                if(a == 0) v = 0;
                else if(a <= 5) { static const int small[6] = {0, 1, 1, 2, 2, 3}; v = small[a]; }
                else if(a <= 889) v = int(std::floor(double(a) / 2.0 + 1.5));
                else v = int(std::floor(2048.0 * (1.0 + std::log(A * double(a) / 32768.0)) / norm + 2.06));
                if(s >= 0 && v > 2047) v = 2047;
                if(s < 0 && v > 2048) v = 2048;
                m_law[i] = uint16_t(s >= 0 ? 2048 + v : 2048 - v);
            }

            // expansion E: code -> 24-bit sample. The A-law expansion with A = 36.856: linear (slope 512) up to y = 1 / (1 + ln A), exponential above,
            // y = |code - 2048| / 2048, rounded to the nearest word; all 4,096 words equal the original (the law T above keeps its own fitted A)
            {
                constexpr double ae = 36.856;
                const double le = std::log(ae);
                for(int c = 0; c < 4096; ++c)
                {
                    const int v = c - 2048, a = std::abs(v);
                    const double y = double(a) / 2048.0;
                    const double mag = 8388608.0 * (y < 1.0 / (1.0 + le) ? y * (1.0 + le) / ae : std::exp(y * (1.0 + le) - 1.0) / ae);
                    int32_t w = int32_t(std::floor(mag + 0.5));
                    if(w > 8388607 && v > 0) w = 8388607;
                    m_expand[size_t(c)] = v < 0 ? -w : w;
                }
            }
            // the recorder's log mantissa table
            for(int i = 0; i < 512; ++i) m_expand[4096 + size_t(i)] = int32_t(std::lround(8388608.0 * (std::log2(1.0 + double(i) / 512.0) - 1.0)));

            // bit-reduction table
            for(int i = 0; i < 128; ++i) m_brr[size_t(i)] = int32_t(std::floor(22712.3515 * std::log2(double(i + 1)) + 0.5));

            // interpolation: 7 taps x 224 phases. The original's kernel is a lowpass sinc (cutoff 0.953 of the Nyquist frequency) in a Blackman window of
            // half-width 4.78 taps, sampled at the fractional position u = ph / 224 and re-centred on the nearest tap (the centre sits at tap 3 + u below
            // u = 0.5 and at tap 2 + u from there on), every phase normalised to the original's DC gain -0.62106. The three numbers (cutoff, half-width,
            // gain) are fitted; rms 0.0022 per coefficient against the original (docs/ROM-TABLES.md).
            {
                constexpr double cutoff = 0.953329, halfWidth = 4.77551;
                for(size_t ph = 0; ph < 224; ++ph)
                {
                    const double u = double(ph) / 224.0;
                    const double centre = u < 0.5 ? 3.0 + u : 2.0 + u;
                    std::array<double, 7> taps{};
                    double sum = 0;
                    for(size_t tp = 0; tp < 7; ++tp)
                    {
                        const double x = double(tp) - centre;
                        const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(pi * cutoff * x) / (pi * cutoff * x);
                        const double r = std::min(std::abs(x) / halfWidth, 1.0);
                        const double window = 0.42 + 0.5 * std::cos(pi * r) + 0.08 * std::cos(2.0 * pi * r);
                        taps[tp] = sinc * window; sum += taps[tp];
                    }
                    for(size_t tp = 0; tp < 7; ++tp) m_interp[224 * tp + ph] = int32_t(std::lround(-0.62106 * taps[tp] / sum * 8388608.0));
                }
            }

            // filters: FIR half (taps for n = 13, 11, ... 1), the extra (centre) tap, the two all-pass coefficients
            {
                const auto i0 = [](double x) { double s = 1, t = 1; for(int k = 1; k < 40; ++k) { t *= (x / 2 / k) * (x / 2 / k); s += t; } return s; };
                const double scale = 0.6238, beta = 10.5, span = 29.5;
                int n = 13;
                for(size_t k = 0; k < 7; ++k, n -= 2)
                {
                    const double ideal = scale * std::sin(pi * n / 2.0) / (pi * n) * i0(beta * std::sqrt(1 - (n / span) * (n / span))) / i0(beta);
                    m_filters[k] = int32_t(std::lround(ideal * 8388608.0));
                }
                m_filters[7] = int32_t(std::lround(0.5 * scale * 8388608.0));
                m_filters[8] = int32_t(std::lround(0.5846 * 8388608.0));
                m_filters[9] = int32_t(std::lround(0.1380 * 8388608.0));
            }
        }

        [[nodiscard]] MdSampleTables fna() const
        {
            MdSampleTables t;
            t.law = m_law.data(); t.expand = m_expand.data(); t.interp = m_interp.data(); t.brr = m_brr.data(); t.filters = m_filters.data();
            return t;
        }
        [[nodiscard]] MdSampleTables view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }

    private:
        std::array<uint16_t, lawCount> m_law{};
        std::array<int32_t, expandCount> m_expand{};
        std::array<int32_t, interpCount> m_interp{};
        std::array<int32_t, brrCount> m_brr{};
        std::array<int32_t, filterCount> m_filters{};
    };
}
