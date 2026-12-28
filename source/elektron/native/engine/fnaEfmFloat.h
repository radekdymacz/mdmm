#pragma once

#include "fnaEfmArith.h"
#include "fnaMdVoiceFloat.h"

#include <array>
#include <cstddef>
#include <cstdint>

// The float stages of the EFM voices (mdvoice::VoicePath::Float, fnaMdVoiceFloat.h). The control path stays the original's integer words
// (frequency words and the pitch sweep, the FM phases and their feedback as exact 39-bit modular phase integers, the noise pair, the clap-burst
// envelope, the reader strides); the per-sample audio is float: sine words (word / 2^23), the enveloped modulator, the carrier phase increment,
// the level envelopes (geometric, one multiply a sample), the mixes and the DC-blocking high-passes (double, the limited output feeds back).
// The oracle is the integer voice (fnaEfmCandidate.h, VoicePath::Exact).
namespace fna::efm::flt
{
    constexpr size_t N = mdvoice::blockLength;
    using mdvoice::wordScale;
    using Row = std::array<float, N>;


    inline float w(const int32_t word) { return float(word) * wordScale; }

    // The DC-blocking high-pass: y[n] = sat(s[n] - s[n-1] + p y[n-1]) with s[n] = c x[n], c = (1 + p) / 2 as the original's coefficient word. The state is
    // the previous scaled input (as the original: a pole change at a knob move scales the new input only, the old product stays), in double (poles near
    // 1 ring for seconds); the limited output feeds back, as the original.
    struct HighPassF
    {
        double s = 0.0, y = 0.0;
        void clear() { s = 0.0; y = 0.0; }
        void run(const float* __restrict in, float* __restrict out, const int32_t poleWord)
        {
            const double p = mdvoice::wordD(poleWord);
            const double c = mdvoice::wordD(HighPass::coefficient(poleWord));
            double sp = s, yp = y;
            for(size_t n = 0; n < N; ++n)
            {
                const double sn = c * double(in[n]);
                yp = mdvoice::satD(sn - sp + p * yp);
                sp = sn;
                out[n] = float(yp);
            }
            s = sp;
            mdvoice::flush(yp, 1.0e-15);
            y = yp;
        }
    };

    // A level envelope: the original's word recursion (v = floor(decay v), an exact integer: the truncation makes a slow decay lose a whole LSB a sample,
    // which a float geometric decay does not and which sets the tail's level and length), applied to the audio as a float row. fill() returns the value
    // before each step, as the original reads the word before it decays.
    struct Level
    {
        int32_t v = 0;
        void clear() { v = 0; }
        // Adds the trigger level, saturating (the original: limitWord(trigger + level)).
        void add(const int32_t triggerWord) { v = limitWord(atHigh(triggerWord) + atHigh(v)); }
        void fill(Row& row, const int32_t decayWord)
        {
            int32_t x = v;
            for(size_t n = 0; n < N; ++n) { row[n] = w(x); x = int32_t((int64_t(decayWord) * x) >> 23); }
            v = x;
        }
    };

    // The FmCore (pitch sweep, modulator envelope, FM pair) over a block, carrier row out. The FM control path is the original's integer arithmetic:
    // a float modulator depth drifts the carrier phase from the oracle's by its word rounding, which high indices turn into a different waveform (the
    // first float core measured 30 dB under the signal there), so the phases, the envelope and the depth stay exact words; the carrier's sine word is the
    // float that leaves.
    inline void coreBlock(const int32_t* __restrict sine, FmCore& core, const int32_t pitch, const int32_t ratio, const int32_t index,
                          const int32_t modulatorDecay, const int32_t feedbackGain, const int32_t sweepDecay, Row& carrier)
    {
        for(size_t n = 0; n < N; ++n) carrier[n] = w(core.step(sine, pitch, ratio, index, modulatorDecay, feedbackGain, sweepDecay));
    }
}
