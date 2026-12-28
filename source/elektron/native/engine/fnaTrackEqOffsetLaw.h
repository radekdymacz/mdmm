#pragma once

#include "fnaTrackEqControlCandidate.h"

#include <cmath>
#include <cstdint>

namespace fna
{
    // The product's own alternative to the four track-EQ offset families and the two scalar families (docs/ROM-TABLES.md, docs/SEQUENCER.md (FNA knob laws: EQ and drive)).
    // Designed from the structure of the equaliser, with a handful of numbers fitted to the original's behaviour; no original word is stored here.
    //
    // The EQ is a matched pole/zero pair of a peaking filter, H(s) = (s^2 + s A / Q + 1) / (s^2 + s / (A Q) + 1), with the gain A = 10^(dB / 40) and a quality
    // factor Q. The original's four per-gain offset families turn out to be exactly this: reading its radius offsets as damping ratios gives A in dB linear in
    // the gain knob (0.234375 dB per step, flat at 63, to a fraction of a step) and a quality factor that FALLS with the gain along two separate branches,
    // one for a cut and one for a boost, each a quadratic of the knob distance g' = EQG - 63:
    //     cut   (EQG < 63):  Q = 1.02844 - 0.0056736 g' + 5.6812e-5 g'^2
    //     boost (EQG > 63):  Q = 2.04206 - 0.0136610 g' + 8.1985e-6 g'^2          (flat, EQG = 63: Q = 1.25)
    // The six numbers are fitted (scripts/fna-rom-alt-fit.py, "trackEqOffsets"); the structure is analysis of the filter, not a copy of any table.
    //
    // From (A, Q) the four index offsets follow in the table's own unit (one index step is a factor 1000^(1/2048) of the radian frequency):
    //     pole angle  L ln sqrt(1 - 1 / (4 A^2 Q^2)),  pole radius  L ln(1 / (2 A Q)),
    //     zero angle  L ln sqrt(1 - A^2 / (4 Q^2)),    zero radius  L ln(A / (2 Q)),          L = 2048 / ln 1000,
    // rounded to the nearest index, and the scalars are read from the two closed-form families at F + offset exactly like the original lookup (so the integer
    // quantisation of the original path is reproduced): the angle word round((2^23 - 1) cos w(i)) and the radius word round(2^23 exp(-w(i))), with
    // w(i) = 2 pi 20 / 44100 * 1000^(i / 2048), indices clamped to the stored ranges of the original (-541..2032 and -601..2032).
    //
    // Against the original over all 128 x 128 knob pairs (engine/fnaRomAlternativesTest.cpp): every offset within two index steps, the filter's magnitude
    // within a fraction of a decibel; the simple closed-form law it replaces (TrackEqKnobLaw) is kept for reference and is 2.4 dB off at worst.
    class TrackEqOffsetLaw
    {
    public:
        static constexpr int knobMax = 127;
        static constexpr int flatGainKnob = 63;
        static constexpr int frequencyIndexMax = 2047;
        static constexpr double dbPerGainStep = 15.0 / 64.0;
        static constexpr double flatQ = 1.25;

        struct Offsets { int poleAngle = 0, poleRadius = 0, zeroAngle = 0, zeroRadius = 0; };

        // The quality factor of a gain knob (0..127).
        static double quality(const int gain)
        {
            const double d = double(gain - flatGainKnob);
            if(gain < flatGainKnob) return 1.0284428060053017 + d * (-0.005673635679380737 + d * 5.681227498798684e-05);
            if(gain > flatGainKnob) return 2.0420622746659314 + d * (-0.013660998612610864 + d * 8.198459913392567e-06);
            return flatQ;
        }
        static Offsets offsets(const int gain)
        {
            constexpr double unit = 2048.0 / 6.907755278982137;   // L = 2048 / ln 1000
            const double a = std::pow(10.0, double(gain - flatGainKnob) * dbPerGainStep / 40.0);
            const double q = quality(gain);
            Offsets o;
            o.poleAngle = nearest(unit * 0.5 * std::log(1.0 - 1.0 / (4.0 * a * a * q * q)));
            o.poleRadius = nearest(unit * std::log(1.0 / (2.0 * a * q)));
            const double zeroTerm = 1.0 - a * a / (4.0 * q * q);
            o.zeroAngle = nearest(unit * 0.5 * std::log(zeroTerm > 1e-9 ? zeroTerm : 1e-9));   // the zero pair turns real at A = 2Q, which no knob reaches
            o.zeroRadius = nearest(unit * std::log(a / (2.0 * q)));
            return o;
        }

        static bool scalars(const int eqf, const int eqg, TrackEqControlCandidate::Scalars& out)
        {
            return eqf >= 0 && eqf <= knobMax && scalarsFromIndices(16 * eqf, eqg, out);
        }
        // Frequency index F = EQF word / 8 (0..2047), gain g = EQG word / 128 (0..127): the same inputs as the original lookup.
        static bool scalarsFromIndices(const int frequencyIndex, const int gain, TrackEqControlCandidate::Scalars& out)
        {
            if(frequencyIndex < 0 || frequencyIndex > frequencyIndexMax || gain < 0 || gain > knobMax) return false;
            const Offsets o = offsets(gain);
            out = {angleWord(frequencyIndex + o.poleAngle), radiusWord(frequencyIndex + o.poleRadius),
                   angleWord(frequencyIndex + o.zeroAngle), radiusWord(frequencyIndex + o.zeroRadius)};
            return true;
        }
        static bool coefficients(const int eqf, const int eqg, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalars(eqf, eqg, s) && TrackEqControlCandidate::generate(s, out);
        }
        static bool coefficientsFromIndices(const int frequencyIndex, const int gain, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalarsFromIndices(frequencyIndex, gain, s) && TrackEqControlCandidate::generate(s, out);
        }

        // The two closed-form scalar families (the cosine and radius words of the index i, clamped to the stored ranges).
        static int32_t angleWord(const int index) { return angleAt(clampIndex(index, -541, 2032)); }
        static int32_t radiusWord(const int index) { return radiusAt(clampIndex(index, -601, 2032)); }

    private:
        static int nearest(const double v) { return int(std::floor(v + 0.5)); }
        static int clampIndex(const int i, const int lo, const int hi) { return i < lo ? lo : i > hi ? hi : i; }
        static double radians(const int index)
        {
            return 2.0 * 3.14159265358979323846 * 20.0 / 44100.0 * std::exp(double(index) / 2048.0 * 6.907755278982137);
        }
        static int32_t angleAt(const int index) { return int32_t(std::floor(8388607.0 * std::cos(radians(index)) + 0.5)); }
        static int32_t radiusAt(const int index)
        {
            const int32_t r = int32_t(std::floor(8388608.0 * std::exp(-radians(index)) + 0.5));
            return r > 8388607 ? 8388607 : r;
        }
    };
}
