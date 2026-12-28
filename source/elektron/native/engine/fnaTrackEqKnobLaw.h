#pragma once

#include "fnaTrackEqControlCandidate.h"
#include <cmath>
#include <cstdint>

namespace fna
{
    // FNA's own track-EQ knob law (docs/SEQUENCER.md (FNA knob laws: EQ and drive)). ORIGINAL DESIGN, an
    // approximation of the original machine's feel, NOT MD-exact and NOT derived
    // from any original table: the original knob tables are ROM data and are never
    // read, copied or fitted here.
    //
    // Design: a textbook analogue peaking-EQ prototype
    //   H(s) = (s^2 + s*A/Q + 1) / (s^2 + s/(A*Q) + 1),  s normalised to the centre,
    // mapped to the z-plane by pole/zero matching (z = exp(s*T)). That gives a
    // pole (cosine x, radius y) and a zero (cosine u, radius v), exactly the four
    // scalars TrackEqControlCandidate consumes.
    //   centre:  w0 = 2*pi*20/44100 * 1000^(i/2048), i = 16*EQF  (20 Hz..~20 kHz)
    //   gain:    A = 10^(dB/40), dB = (EQG-63) * 15/64 (flat at 63; the cut is the
    //            exact reciprocal of the boost; +15.0 dB at 127, -14.77 dB at 0)
    //   pole:    r = exp(-w0/(2*A*Q)),   theta = w0*sqrt(1 - 1/(4*A^2*Q^2))
    //   zero:    r = exp(-A*w0/(2*Q)),   theta = w0*sqrt(1 - A^2/(4*Q^2))
    //   x,u = round((2^23-1)*cos(theta)),  y,v = round(2^23*exp(-damping))
    // Q = 1.25 keeps both root pairs complex over the whole knob range (the zero
    // pair would turn real at A = 2Q = 2.5, i.e. 15.9 dB, which the knob never
    // reaches).
    //
    // Everything is computed at configuration time (a handful of libm calls); the
    // audio callback only ever sees the resulting integer coefficients. The result
    // is checked bit-identical native vs WASM over all 128x128 knob pairs by
    // fnaTrackKnobLawTest.
    class TrackEqKnobLaw
    {
    public:
        static constexpr int knobMax = 127;
        static constexpr int flatGainKnob = 63;           // EQG with identical pole and zero
        static constexpr double dbPerGainStep = 15.0 / 64.0; // constant dB per EQG step
        static constexpr double q = 1.25;                  // prototype quality factor
        static constexpr int frequencyIndexPerKnob = 16;   // 2048 indices span 1000x; 128 knobs

        static constexpr int frequencyIndexMax = 2047;

        static bool scalars(int eqf, int eqg, TrackEqControlCandidate::Scalars& out)
        {
            if(eqf < 0 || eqf > knobMax) return false;
            return scalarsFromIndices(frequencyIndexPerKnob * eqf, eqg, out);
        }

        // The same law on the published control-word indices (EQF index 0..2047 = word/8,
        // EQG 0..127 = word/128). Knob k maps to index 16*k, so scalars() is this call.
        static bool scalarsFromIndices(int frequencyIndex, int eqg, TrackEqControlCandidate::Scalars& out)
        {
            if(frequencyIndex < 0 || frequencyIndex > frequencyIndexMax || eqg < 0 || eqg > knobMax) return false;
            const double pi = 3.14159265358979323846;
            const double w0 = 2.0 * pi * 20.0 / 44100.0 *
                std::exp(double(frequencyIndex) / 2048.0 * std::log(1000.0));
            const double a = std::exp(double(eqg - flatGainKnob) * dbPerGainStep / 40.0 * std::log(10.0));
            const double poleDamping = w0 / (2.0 * a * q);
            const double zeroDamping = a * w0 / (2.0 * q);
            const double poleAngle = w0 * std::sqrt(1.0 - 1.0 / (4.0 * a * a * q * q));
            const double zeroAngle = w0 * std::sqrt(1.0 - a * a / (4.0 * q * q));
            out = {angleWord(poleAngle), radiusWord(poleDamping), angleWord(zeroAngle), radiusWord(zeroDamping)};
            return true;
        }

        // Scalars, then the exact recovered coefficient recurrence.
        static bool coefficients(int eqf, int eqg, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalars(eqf, eqg, s) && TrackEqControlCandidate::generate(s, out);
        }

        static bool coefficientsFromIndices(int frequencyIndex, int eqg, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalarsFromIndices(frequencyIndex, eqg, s) && TrackEqControlCandidate::generate(s, out);
        }

    private:
        static int32_t nearest(double v) { return int32_t(std::floor(v + 0.5)); }
        static int32_t angleWord(double theta) { return nearest(8388607.0 * std::cos(theta)); }
        static int32_t radiusWord(double damping)
        {
            const int32_t r = nearest(8388608.0 * std::exp(-damping));
            return r > 8388607 ? 8388607 : r;
        }
    };
}
