#pragma once

#include <cstddef>

#include "fnaTrxSdCandidate.h"
#include "romTables/trxSdClipCurve.h"
#include "romTables/trxSdPitchCos.h"
#include "romTables/trxSdPitchDecay.h"
#include "romTables/trxSdWindow.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // The data tables of TRX-SD, from two sources (docs/DSP-MD.md (TRX-SD (analogue-model snare drum) machine review), "Tables and provenance"):
    //
    //   Original  the words of the original firmware, compiled in from engine/romTables/trxSd*.h (owner
    //             decision 2026-10-16: match the original sound now, replace later; not releasable).
    //   Fna       FNA's own replacements, generated here without any original data:
    //             - pitch/decay coefficients: the closed form of a three-parameter fit to the original
    //               curves (pole angle phi = f0 * 2^(i/k), c1 = 2^22.5 cos(phi), c2 = 2^22.5 exp(-phi/Q));
    //             - CLIP curve: 2^23 * exp(-a * exp(-b * i)), a fit of the original 198 values;
    //             - snap window: a designed noise burst (integer-only: 32-bit LCG, one high-pass pole and two
    //               low-pass poles, three-piece exponential envelope), rms-shaped like a snare crack.
    //
    // generate() allocates nothing. The window is integer arithmetic only, so it is bit-identical on every
    // platform; the pitch and CLIP curves use libm and are pinned within one LSB by the unit test.
    class TrxSdTables
    {
    public:
        enum class Source : uint8_t { Original, Fna };
#ifdef FNA_TRX_SD_FNA_TABLES
        static bool defaultOriginal() { return false; }
#else
        static bool defaultOriginal() { return romTablesThere(); }
#endif
        struct View
        {
            const int32_t* pitchCos = nullptr;
            const int32_t* pitchDecay = nullptr;
            const int32_t* window = nullptr;
            const int32_t* clipCurve = nullptr;
        };

        static View original()
        {
            return {romTables::trxSdPitchCos.data(), romTables::trxSdPitchDecay.data(), romTables::trxSdWindow.data(),
                    romTables::trxSdClipCurve.data()};
        }

        void generate()
        {
            generatePitch();
            generateClip();
            generateWindow();
        }
        [[nodiscard]] View fna() const { return {m_pitchCos.data(), m_pitchDecay.data(), m_window.data(), m_clip.data()}; }
        [[nodiscard]] View view(Source source) const { return source == Source::Original ? original() : fna(); }
        // The CLIP curve a host uses when it converts knobs without an engine at hand.
        static const int32_t* defaultClipCurve()
        {
            if(defaultOriginal()) return original().clipCurve;
            else
            {
                static const TrxSdTables fnaTables = [] { TrxSdTables t; t.generate(); return t; }();
                return fnaTables.m_clip.data();
            }
        }

    private:
        void generatePitch()
        {
            constexpr double f0 = 8.92024419e-02, k = 205.503143, q = 6.93138973, scale = 5931641.601515722;   // 2^22.5
            for(size_t i = 0; i < TrxSdCandidate::pitchSteps; ++i)
            {
                const double phi = f0 * std::exp2(double(i) / k);
                m_pitchCos[i] = int32_t(std::lround(scale * std::cos(phi)));
                m_pitchDecay[i] = int32_t(std::lround(scale * std::exp(-phi / q)));
            }
        }
        void generateClip()
        {
            constexpr double a = 12.091215381478163, b = 0.03131114602633581;
            for(size_t i = 0; i < TrxSdCandidate::clipCurveLength; ++i)
            {
                const long v = std::lround(8388608.0 * std::exp(-a * std::exp(-b * double(i))));
                m_clip[i] = int32_t(v > 0x7fffff ? 0x7fffff : v);
            }
        }
        void generateWindow()
        {
            // Envelope breakpoints at sample 0, 512, 1024, 2048, 3072, 4096; the per-sample factors are Q30.
            constexpr int64_t startLevel = 2409556629;   // Q30, includes 1 / rms of the filtered noise
            constexpr int64_t factors[5] = {1073205227, 1072556118, 1072596969, 1072418431, 1072467098};
            constexpr size_t ends[5] = {512, 1024, 2048, 3072, 4096};
            uint32_t seed = 12345;
            int64_t highpass = 0, previous = 0, lowA = 0, lowB = 0, level = startLevel;
            size_t segment = 0;
            for(size_t n = 0; n < TrxSdCandidate::windowLength; ++n)
            {
                seed = seed * 1664525u + 1013904223u;
                const int64_t x = int64_t(seed >> 8) - (int64_t(1) << 23);
                highpass = (22 * (highpass + x - previous)) >> 5;
                previous = x;
                lowA += (18 * (highpass - lowA)) >> 5;
                lowB += (18 * (lowA - lowB)) >> 5;
                if(n == ends[segment]) ++segment;
                const int64_t value = (lowB * level) >> 30;
                level = (level * factors[segment]) >> 30;
                const int64_t rounded = ((value + 128) >> 8) * 256;
                m_window[n] = int32_t(rounded > 0x7fff00 ? 0x7fff00 : rounded < -0x7fff00 ? -0x7fff00 : rounded);
            }
        }

        std::array<int32_t, TrxSdCandidate::pitchSteps> m_pitchCos{}, m_pitchDecay{};
        std::array<int32_t, TrxSdCandidate::clipCurveLength> m_clip{};
        std::array<int32_t, TrxSdCandidate::windowLength> m_window{};
    };

    // FNA's default TRX-SD controls (docs/DSP-MD.md (TRX-SD (analogue-model snare drum) machine review)): the default knobs through the default CLIP curve.
    inline TrxSdCandidate::Raw defaultTrxSdControls()
    {
        TrxSdCandidate::Raw raw;
        TrxSdCandidate::fromKnobs(TrxSdCandidate::defaultKnobs(), raw, TrxSdTables::defaultClipCurve());
        return raw;
    }
}
