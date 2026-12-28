#pragma once

// The built-in source of the machines that play something loaded (WAVE, MULTI, GR-WAVE, GR-SMP): a track that picks one of them from the Engines chooser has no
// instrument yet, and a machine without a source is a silent track. Session::ensureDefaultSource puts these two buffers into the sample pool (the same pool a pack
// instrument uses, reserved keys) and loads a plan from them, so the machine sounds the moment it is picked; a loaded instrument replaces it. Independently written,
// generated from arithmetic here: no recording, no pack.
//
//   wave  8 frames of 2048 samples, a morph from a sine through a triangle and a saw to a square and a rich pulse (additive, band-limited by construction).
//   sample one C4 note (261.6 Hz at 44.1 kHz), a plucked harmonic tone with a short attack and a decay, 1.5 s: a keyed MULTI zone and a grain source.
// Both peak at about 0.5 of full scale; the machine's own trim (ownEngineTrim) brings the track to the internal level like every machine.

#include "fnaMulti.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    constexpr uint64_t defaultWaveKey = 0x464e41445746'0001ull;     // "FNADWF" + 1
    constexpr uint64_t defaultSampleKey = 0x464e41445346'0002ull;   // "FNADSF" + 2
    constexpr size_t defaultWaveFrames = 8;
    constexpr double defaultSampleRoot = 60.0;

    inline std::vector<int16_t> makeDefaultWavePcm()
    {
        constexpr double kPi = 3.14159265358979323846;
        std::vector<int16_t> pcm(defaultWaveFrames * waveFrameSize);
        for(size_t f = 0; f < defaultWaveFrames; ++f)
        {
            // harmonic amplitudes of the frame: 0 sine, 1 triangle, 2 saw, 3 square, then the same shapes with a brighter edge
            std::vector<double> x(waveFrameSize, 0.0);
            double peak = 0.0;
            for(size_t i = 0; i < waveFrameSize; ++i)
            {
                const double ph = 2.0 * kPi * double(i) / double(waveFrameSize);
                double v = 0.0;
                for(int h = 1; h <= 40; ++h)
                {
                    double a = 0.0;
                    switch(f)
                    {
                        case 0: a = h == 1 ? 1.0 : 0.0; break;
                        case 1: a = (h & 1) ? ((h & 2) ? -1.0 : 1.0) / double(h * h) : 0.0; break;
                        case 2: a = 1.0 / double(h); break;
                        case 3: a = (h & 1) ? 1.0 / double(h) : 0.0; break;
                        case 4: a = 1.0 / std::sqrt(double(h)); break;
                        case 5: a = (h & 1) ? 1.0 / std::sqrt(double(h)) : 0.0; break;
                        case 6: a = (h % 3 == 1) ? 1.0 / double(h) : 0.0; break;
                        default: a = h <= 12 ? 1.0 / double(h) : 0.0; break;
                    }
                    v += a * std::sin(double(h) * ph);
                }
                x[i] = v;
                peak = std::max(peak, std::fabs(v));
            }
            for(size_t i = 0; i < waveFrameSize; ++i) pcm[f * waveFrameSize + i] = int16_t(std::lround(0.5 * 32767.0 * x[i] / (peak > 0.0 ? peak : 1.0)));
        }
        return pcm;
    }

    inline std::vector<int16_t> makeDefaultSamplePcm()
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double rate = 44100.0, hz = 261.6255653005986;
        std::vector<int16_t> pcm(size_t(1.5 * rate));
        std::vector<double> x(pcm.size());
        double peak = 0.0;
        for(size_t n = 0; n < x.size(); ++n)
        {
            const double t = double(n) / rate;
            double v = 0.0;
            for(int h = 1; h <= 10; ++h) v += std::sin(2.0 * kPi * hz * double(h) * t) / double(h) * std::exp(-t * (2.0 + 1.5 * double(h)));
            x[n] = v * std::min(1.0, t / 0.003) * std::min(1.0, (1.5 - t) / 0.05);
            peak = std::max(peak, std::fabs(x[n]));
        }
        for(size_t n = 0; n < x.size(); ++n) pcm[n] = int16_t(std::lround(0.5 * 32767.0 * x[n] / (peak > 0.0 ? peak : 1.0)));
        return pcm;
    }

    // Plan words (fnaMulti.h, fnaWaveTable.h) over the two reserved pool buffers.
    inline std::vector<int32_t> defaultWaveWords()
    {
        return { waveTableMagic, 1, int32_t(defaultWaveFrames), 80, 127, 0, 40, 0, int32_t(uint32_t(defaultWaveKey)), int32_t(uint32_t(defaultWaveKey >> 32)) };
    }
    inline std::vector<int32_t> defaultSampleWords()
    {
        std::vector<int32_t> w{ multiPlanMagic, 1, 1, 80, 127, 0, 40, 0 };
        const int32_t zone[multiPlanZoneWords] = { int32_t(uint32_t(defaultSampleKey)), int32_t(uint32_t(defaultSampleKey >> 32)), 44100, int32_t(defaultSampleRoot * 100.0), 0, 127, 1, 127, 0, 0, 0, 0, 0, 0, 0, 0 };
        w.insert(w.end(), zone, zone + multiPlanZoneWords);
        return w;
    }
}
