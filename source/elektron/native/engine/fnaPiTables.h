#pragma once

#include "fnaTableSource.h"
#include "fnaRomAlternatives.h"
#include "fnaOriginalSamples.h"
#include "romTables/echoFilterCoefficient.h"
#include "romTables/gateLevel.h"
#include "romTables/piBdExciter.h"
#include "romTables/piDecayLong.h"
#include "romTables/piMlExciter.h"
#include "romTables/piMtExciter.h"
#include "romTables/piMtModeFrequency.h"
#include "romTables/piRcFilterA.h"
#include "romTables/piRsClick.h"
#include "romTables/piRsRattleDecay.h"
#include "romTables/piRcFilterB.h"
#include "romTables/piSdRattleDecay.h"
#include "romTables/piSdWindow.h"
#include "romTables/piModalDecay.h"
#include "romTables/piModalRadius.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The table data of the P-I family (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine), "Tables and provenance"), from two sources:
    //
    //   Original  the words of the original tables, compiled in from engine/romTables/ (owner decision 2026-10-16: match the
    //             original sound now, replace later; builds containing them are not releasable):
    //               exciter   P-I-BD's 1,480-word exciter sample            (piBdExciter.h)
    //               radius    R[512], the modal radius by T60 index           (piModalRadius.h, shared by the family)
    //               decay     C[512] = R^128, the loop gain by DEC index      (piModalDecay.h, shared by the family)
    //               control   the CPU's 256-entry one-pole table T4, which the HAMR and DAMP writers index
    //                         (echoFilterCoefficient.h: the same CPU table the Echo / Gate Box / Dynamix writers read)
    //   Fna       FNA's own data, generated here without any original data:
    //               radius, decay   the closed forms round(2^23 10^(-3 / (44100 T))) and round(2^23 10^(-384 / (44100 T))) with
    //                               T = 0.0005 + 3.9995 i / 511 seconds (503 and 505 of 512 words equal, the rest one LSB off);
    //               control         the CPU one-pole table by the fitted law of romAlt::EchoFilterWords (two polynomials of ln(cutoff) in the
    //                               index, at most 5,041 words from the original, the earlier 13-anchor curve was up to 78,793 off);
    //               exciter         a designed excitation (integer arithmetic only): a low-passed noise burst under a smooth
    //                               attack (peak at word 212) and an exponential decay that fades out by word 800, plus a
    //                               parabolic thump; scaled to peak 0.5 as the original. It is not the original waveform.
    //
    // The three modal constants of P-I-BD (frequency words, radius-index scales, gains) are closed forms in the machine itself.
    // generate() allocates nothing.
    class PiFnaTables
    {
    public:
        static constexpr size_t exciterLength = 1480, modalLength = 512, controlLength = 256;
        // The data of the later family members (P-I-MT .. P-I-HH, docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)), all borrowed through the same View:
        //   exciterMt, exciterMl, sdWindow   the exciter samples of MT (1,676 words), ML (2,681) and SD (1,131)
        //   modeFrequencyMt                  16 words: MT's UA[0..7] (TUNE = 0) then UB[0..7] (TUNE = maximum), negative
        //   sdRattleDecay                    SD's T7[128] (the rattle-gate decay by RDEC)
        //   decayLong                        the CPU decay table DT[692..919] (228 words): ML reads DT[792..919] (index - 692),
        //                                    RC / CC / HH read it for GRAB / CLOS
        //   clickRs, rsRattleDecay           RS's click sample (586 words) and T3[64] (the rattle-gate decay by RDEC)
        //   hardLevel                        CC's HT[128] (the CPU Gate Box level map, also gateLevel.h)
        //   filterA, filterB                 the cluster-B biquad tables: 128 records of 4 words (T0..T3) each
        static constexpr size_t mtExciterLength = 1676, mlExciterLength = 2681, sdWindowLength = 1131, rsClickLength = 586, decayLongFirst = 692,
                                decayLongLength = 228, filterLength = 512;
        struct View
        {
            const int32_t* exciter = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decay = nullptr;
            const int32_t* control = nullptr;
            const int32_t* exciterMt = nullptr;
            const int32_t* modeFrequencyMt = nullptr;
            const int32_t* exciterMl = nullptr;
            const int32_t* sdWindow = nullptr;
            const int32_t* sdRattleDecay = nullptr;
            const int32_t* clickRs = nullptr;
            const int32_t* rsRattleDecay = nullptr;
            const int32_t* decayLong = nullptr;
            const int32_t* hardLevel = nullptr;
            const int32_t* filterA = nullptr;
            const int32_t* filterB = nullptr;
        };

        static View original()
        {
            View v;
            v.exciter = romTables::piBdExciter.data(); v.radius = romTables::piModalRadius.data(); v.decay = romTables::piModalDecay.data();
            v.control = romTables::echoFilterCoefficient.data();
            v.exciterMt = romTables::piMtExciter.data(); v.modeFrequencyMt = romTables::piMtModeFrequency.data();
            v.exciterMl = romTables::piMlExciter.data(); v.sdWindow = romTables::piSdWindow.data();
            v.sdRattleDecay = romTables::piSdRattleDecay.data(); v.clickRs = romTables::piRsClick.data(); v.rsRattleDecay = romTables::piRsRattleDecay.data(); v.decayLong = romTables::piDecayLong.data();
            v.hardLevel = romTables::gateLevel.data(); v.filterA = romTables::piRcFilterA.data(); v.filterB = romTables::piRcFilterB.data();
            return v;
        }
        void generate()
        {
            for(size_t i = 0; i < modalLength; ++i)
            {
                const double t60 = 0.0005 + 3.9995 * double(i) / 511.0;
                m_radius[i] = word(8388608.0 * std::pow(10.0, -3.0 / (44100.0 * t60)));
                m_decay[i] = word(8388608.0 * std::pow(10.0, -384.0 / (44100.0 * t60)));
            }
            generateControl();
            generateExciter();
            generateLater();
            // A build with the original recordings (fnaOriginalSamples.h) is excited by those.
            const auto& recorded = originalSamples();
            const auto take = [](const OriginalWords& from, auto& to) { if(from.is(to.size())) std::copy_n(from.words, to.size(), to.data()); };
            take(recorded.piBd, m_exciter); take(recorded.piSd, m_sdWindow); take(recorded.piMt, m_exciterMt);
            take(recorded.piMl, m_exciterMl); take(recorded.piRs, m_clickRs);
        }
        [[nodiscard]] View fna() const
        {
            View v;
            v.exciter = m_exciter.data(); v.radius = m_radius.data(); v.decay = m_decay.data(); v.control = m_control.data();
            v.exciterMt = m_exciterMt.data(); v.modeFrequencyMt = m_modeFrequencyMt.data(); v.exciterMl = m_exciterMl.data();
            v.sdWindow = m_sdWindow.data(); v.sdRattleDecay = m_sdRattleDecay.data(); v.clickRs = m_clickRs.data(); v.rsRattleDecay = m_rsRattleDecay.data(); v.decayLong = m_decayLong.data();
            v.hardLevel = m_hardLevel.data(); v.filterA = m_filterA.data(); v.filterB = m_filterB.data();
            return v;
        }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // What a host uses for knob conversion without an engine at hand (the original, the default source).
        static const int32_t* defaultControlTable() { return defaultView().control; }
        // The tables a host or a default control set uses without an engine at hand.
        static View defaultView() { if constexpr(romTablesCompiled) return original(); else return generatedTables<PiFnaTables>().fna(); }

    private:
        static int32_t word(const double value)
        {
            const double rounded = std::floor(value + 0.5);
            return int32_t(rounded > 8388607.0 ? 8388607.0 : rounded < 0.0 ? 0.0 : rounded);
        }
        void generateControl()
        {
            romAlt::EchoFilterWords table;   // the CPU one-pole table: two fitted polynomials of ln(cutoff) (fnaRomAlternatives.h)
            table.generate();
            for(size_t i = 0; i < controlLength; ++i) m_control[i] = table.words[i];
        }
        // Integer arithmetic only, so the same words on every platform.
        void generateExciter()
        {
            constexpr size_t active = 800, attack = 212, thump = 520, fadeFrom = 640, fadeLength = 160;
            constexpr int64_t decayFactor = 1068105397;   // exp(-1/190) in Q30
            uint32_t seed = 0x1234;
            int64_t lowpass = 0, level = int64_t(1) << 30, peak = 1;
            for(size_t n = 0; n < active; ++n)
            {
                seed = seed * 1664525u + 1013904223u;
                const int64_t noise = int64_t(seed >> 8) - (int64_t(1) << 23);
                lowpass += (7209 * (noise - lowpass)) >> 15;
                int64_t envelope;
                if(n < attack)
                {
                    const int64_t t = (int64_t(n) << 15) / int64_t(attack);
                    envelope = (t * t) >> 15;
                }
                else
                {
                    envelope = level >> 15;
                    level = (level * decayFactor) >> 30;
                }
                if(n >= fadeFrom)
                {
                    const int64_t t = (int64_t(n - fadeFrom) << 15) / int64_t(fadeLength);
                    const int64_t smooth = (t * t * (3 * 32768 - 2 * t)) >> 30;
                    envelope = (envelope * (32768 - smooth)) >> 15;
                }
                int64_t value = (lowpass * 9) / 4;
                if(n < thump)
                    value += (((int64_t(4) * int64_t(n) * int64_t(thump - n)) << 15) / int64_t(thump * thump)) * 3774873 / 32768;   // 0.45 * 2^23
                const int64_t shaped = (value * envelope) >> 15;   // below 2^25: the words hold it until the scaling pass
                m_exciter[n] = int32_t(shaped);
                const int64_t magnitude = shaped < 0 ? -shaped : shaped;
                if(magnitude > peak) peak = magnitude;
            }
            for(size_t n = 0; n < exciterLength; ++n) m_exciter[n] = int32_t((int64_t(m_exciter[n]) * 4194304) / peak);
        }

        // ---- the later family members' FNA alternatives (no original data) ----
        // A designed burst in integer arithmetic: low-passed noise under a smooth attack and an exponential decay, faded out over
        // `fadeLength` words from `fadeFrom`; scaled to `peakWord`; words from `active` on are zero.
        static void burst(int32_t* out, const size_t length, const size_t active, const size_t attack, const size_t fadeFrom,
                          const size_t fadeLength, const int64_t decayFactor, const uint32_t startSeed, const int64_t peakWord)
        {
            uint32_t seed = startSeed;
            int64_t lowpass = 0, level = int64_t(1) << 30, peak = 1;
            for(size_t n = 0; n < length; ++n) out[n] = 0;
            for(size_t n = 0; n < active; ++n)
            {
                seed = seed * 1664525u + 1013904223u;
                const int64_t noise = int64_t(seed >> 8) - (int64_t(1) << 23);
                lowpass += (7209 * (noise - lowpass)) >> 15;
                int64_t envelope;
                if(n < attack)
                {
                    const int64_t t = (int64_t(n) << 15) / int64_t(attack);
                    envelope = (t * t) >> 15;
                }
                else
                {
                    envelope = level >> 15;
                    level = (level * decayFactor) >> 30;
                }
                if(n >= fadeFrom)
                {
                    const int64_t t = (int64_t(n - fadeFrom) << 15) / int64_t(fadeLength);
                    const int64_t smooth = (t * t * (3 * 32768 - 2 * t)) >> 30;
                    envelope = (envelope * (32768 - smooth)) >> 15;
                }
                const int64_t shaped = (((lowpass * 9) / 4) * envelope) >> 15;
                out[n] = int32_t(shaped);
                const int64_t magnitude = shaped < 0 ? -shaped : shaped;
                if(magnitude > peak) peak = magnitude;
            }
            for(size_t n = 0; n < active; ++n) out[n] = int32_t((int64_t(out[n]) * peakWord) / peak);
        }
        static int32_t roundWord(const double value)
        {
            const double r = std::floor(value + 0.5);
            return int32_t(r > 8388607.0 ? 8388607.0 : r < -8388608.0 ? -8388608.0 : r);
        }
        // MT's mode frequencies (Hz at 44.1 kHz and PTCH 64) at TUNE 0; TUNE doubles modes 1 and 4 (UB). The word is the negative
        // of round(2^23 sqrt2 2 pi f / 44100).
        void generateModeFrequencies()
        {
            constexpr double hz[8] = {137.1, 140.5, 151.5, 269.7, 272.8, 289.4, 319.6, 895.8};
            for(size_t j = 0; j < 8; ++j)
            {
                const int32_t a = -roundWord(8388608.0 * 1.4142135623730951 * 6.283185307179586 * hz[j] / 44100.0);
                m_modeFrequencyMt[j] = a;
                m_modeFrequencyMt[8 + j] = (j == 1 || j == 4) ? 2 * a : a;
            }
        }
        // The cluster-B biquad tables: a bilinear 2nd-order design 0.5 (s^2 + k w^2) / (s^2 + s w / Q + w^2) (A, high-pass, stop band
        // -30 dB, Q 0.71856) or 0.5 (k s^2 + w^2) / (same) (B, low-pass, k = 10^-0.75, Q 0.779837). Record = T0 = -a2,
        // T1 = (-a1 - 1) / 2, T2 = b0 = b2, T3 = b1 (y[n] = (1 + 2 T1) y[n-1] + T0 y[n-2] + T2 (x[n] + x[n-2]) + T3 x[n-1]). The
        // corner frequency of record i is interpolated in ln(Hz) between nine anchors (records 0, 16, .. 112, 127).
        static void filterTable(int32_t* out, const bool highPass, const double* anchorHz)
        {
            constexpr int anchorIndex[9] = {0, 16, 32, 48, 64, 80, 96, 112, 127};
            const double k = highPass ? 0.031622776601683794 : 0.17782794100389229, q = highPass ? 0.71856 : 0.779837;
            size_t segment = 0;
            for(int i = 0; i < 128; ++i)
            {
                while(segment + 2 < 9 && i > anchorIndex[segment + 1]) ++segment;
                const double u = double(i - anchorIndex[segment]) / double(anchorIndex[segment + 1] - anchorIndex[segment]);
                const double fc = std::exp(std::log(anchorHz[segment]) * (1.0 - u) + std::log(anchorHz[segment + 1]) * u);
                const double w = std::tan(3.14159265358979323846 * fc / 44100.0);
                const double a0 = 1.0 + w / q + w * w, a1 = (2.0 * w * w - 2.0) / a0, a2 = (1.0 - w / q + w * w) / a0;
                const double n0 = highPass ? 1.0 + k * w * w : k + w * w, n1 = highPass ? 2.0 * (k * w * w - 1.0) : 2.0 * (w * w - k);
                out[4 * i] = roundWord(-a2 * 8388608.0);
                out[4 * i + 1] = roundWord((-a1 - 1.0) / 2.0 * 8388608.0);
                out[4 * i + 2] = roundWord(0.5 * n0 / a0 * 8388608.0);
                out[4 * i + 3] = roundWord(0.5 * n1 / a0 * 8388608.0);
            }
        }
        void generateLater()
        {
            burst(m_exciterMt.data(), mtExciterLength, 1500, 60, 1200, 300, 1072000000, 0x5eed1, 4194304);
            burst(m_exciterMl.data(), mlExciterLength, 2400, 70, 2000, 400, 1072500000, 0x5eed2, 7729752);
            burst(m_sdWindow.data(), sdWindowLength, 750, 40, 600, 150, 1070000000, 0x5eed3, 4194304);
            burst(m_clickRs.data(), rsClickLength, 480, 25, 380, 100, 1068000000, 0x5eed4, 4194304);
            generateModeFrequencies();
            for(size_t i = 0; i < 64; ++i) m_rsRattleDecay[i] = roundWord(8388608.0 * std::exp(-std::exp(-2.8930386 - 0.0313109 * double(i))));
            // Both decay curves are one Gompertz family 2^23 exp(-exp(c - 0.0313 i)) (fitted to the words, not copied from them).
            for(size_t i = 0; i < 128; ++i) m_sdRattleDecay[i] = roundWord(8388608.0 * std::exp(-std::exp(-0.8891274 - 0.0313111 * double(i))));
            for(size_t i = 0; i < decayLongLength; ++i)
                m_decayLong[i] = roundWord(8388608.0 * std::exp(-std::exp(22.2811247 - 0.0313111478 * double(decayLongFirst + i))));
            for(size_t i = 0; i < 128; ++i)
                m_hardLevel[i] = i == 0 ? 0 : roundWord(65535.0 * std::exp(9.0 * (double(i) / 127.0 - 1.0)));
            constexpr double hzA[9] = {875.75, 1137.0, 1475.5, 1913.0, 2476.0, 3196.5, 4108.75, 5246.0, 6534.5};
            constexpr double hzB[9] = {5739.5, 6431.0, 7235.5, 8181.5, 9307.5, 10664.25, 12318.75, 14352.5, 16677.5};
            filterTable(m_filterA.data(), true, hzA);
            filterTable(m_filterB.data(), false, hzB);
        }

        std::array<int32_t, exciterLength> m_exciter{};
        std::array<int32_t, mtExciterLength> m_exciterMt{};
        std::array<int32_t, 16> m_modeFrequencyMt{};
        std::array<int32_t, mlExciterLength> m_exciterMl{};
        std::array<int32_t, sdWindowLength> m_sdWindow{};
        std::array<int32_t, 128> m_sdRattleDecay{}, m_hardLevel{};
        std::array<int32_t, rsClickLength> m_clickRs{};
        std::array<int32_t, 64> m_rsRattleDecay{};
        std::array<int32_t, decayLongLength> m_decayLong{};
        std::array<int32_t, filterLength> m_filterA{}, m_filterB{};
        std::array<int32_t, modalLength> m_radius{}, m_decay{};
        std::array<int32_t, controlLength> m_control{};
    };
}
