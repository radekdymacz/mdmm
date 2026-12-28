#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // FNA's own transient pair for TRX-BD (docs/DSP-MD.md (TRX-BD (analogue-model bass drum) machine review), "Transient provenance").
    //
    // The recovered voice plays two 288-word windows (6.5 ms at 44.1 kHz) during the nine blocks after
    // a trigger. The original windows are uploaded ROM sample data and are not part of this product.
    // These two shapes are designed here from the role the windows play, with round design numbers:
    //
    //   T1 "click": a short exponentially decaying sine chirp, falling from 480 Hz to 95 Hz with a
    //      70-sample sweep time constant and a 140-sample amplitude time constant, peak 0.95, with a
    //      raised-cosine fade to zero over the last 64 samples.
    //   T2 "push":  one smooth positive lobe, 0.80 * sin(pi * (n + 0.5) / 288)^2, i.e. a raised-cosine
    //      pulse that rises from and returns to zero.
    //
    // Both start and end at (almost) zero so the hand-over from the fade block to the window and from
    // the window to the sine voice (which starts at phase 0) has no step. No original sample, no fit to
    // an original sample and no original statistic was used to choose any number above. Values are
    // quantised to multiples of 256 (16-bit resolution, the word format the voice expects).
    //
    // generate() allocates nothing and is deterministic for a given libm; the unit test pins a checksum
    // so a platform difference (native, WebAssembly) would be reported.
    class TrxBdFnaTransient
    {
    public:
        static constexpr size_t length = 288;
        using Window = std::array<int32_t, length>;

        static void generate(Window& click, Window& push)
        {
            constexpr double pi = 3.14159265358979323846264338327950288;
            constexpr double sampleRate = 44100.0;
            constexpr double startHz = 480.0, endHz = 95.0, sweepSamples = 70.0, ampSamples = 140.0;
            constexpr size_t fadeStart = length - 64;
            double phase = 0.0;
            for(size_t n = 0; n < length; ++n)
            {
                const double t = double(n);
                double taper = 1.0;
                if(n >= fadeStart) taper = 0.5 * (1.0 + std::cos(pi * double(n - fadeStart) / 64.0));
                click[n] = quantise(0.95 * std::sin(phase) * std::exp(-t / ampSamples) * taper);
                const double hz = endHz + (startHz - endHz) * std::exp(-t / sweepSamples);
                phase += 2.0 * pi * hz / sampleRate;
                const double lobe = std::sin(pi * (t + 0.5) / double(length));
                push[n] = quantise(0.80 * lobe * lobe);
            }
        }

    private:
        static int32_t quantise(double value)
        {
            // value in about [-1, 1): round to the nearest multiple of 256 in the 24-bit word.
            return int32_t(std::lround(value * 32768.0)) * 256;
        }
    };
}
