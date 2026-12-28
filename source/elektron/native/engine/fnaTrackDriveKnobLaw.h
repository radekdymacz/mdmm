#pragma once

#include "fnaTrackDriveAudioCandidate.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fna
{
    // FNA's own track-drive knob law (docs/SEQUENCER.md (FNA knob laws: EQ and drive)). ORIGINAL DESIGN, an
    // approximation, NOT MD-exact; no original table is read or copied. The endpoints
    // are the original's observed input-gain range; the curve between them is ours.
    //
    // DIST knob 0..127 -> raw 128*k -> bucket floor(raw/64) = 2k (0..254; the
    // bucket space has 256 entries, 0..255, so the odd buckets and 255 are reachable
    // directly through plan(bucket)).
    //   inputGain[b]  = 131072 * (8388607/131072)^(b/255)   constant dB per bucket
    //                   (36.12 dB across the range, 0.1416 dB per bucket)
    //   outputGain[b] = max(524288, inputGain[255-b])        FNA make-up choice:
    //                   loud drive settings are attenuated after the clipper
    // The floor and curve shape are our design constants. Computed at configuration
    // time; the audio callback only sees the two integer words.
    class TrackDriveKnobLaw
    {
    public:
        static constexpr int knobMax = 127;
        static constexpr int bucketCount = 256;
        static constexpr int32_t inputMin = 131072;      // bucket 0
        static constexpr int32_t inputMax = 8388607;     // bucket 255 (full scale)
        static constexpr int32_t outputFloor = 524288;   // minimum make-up gain

        static int32_t inputGain(int bucket)
        {
            if(bucket <= 0) return inputMin;
            if(bucket >= bucketCount - 1) return inputMax;
            const double ratio = double(inputMax) / double(inputMin);
            const int32_t g = int32_t(std::floor(double(inputMin) *
                std::exp(double(bucket) / double(bucketCount - 1) * std::log(ratio)) + 0.5));
            return std::clamp(g, inputMin, inputMax);
        }

        static bool plan(int bucket, TrackDriveAudioCandidate::Plan& out)
        {
            if(bucket < 0 || bucket >= bucketCount) return false;
            out.inputGain = inputGain(bucket);
            out.outputGain = std::max(outputFloor, inputGain(bucketCount - 1 - bucket));
            return true;
        }

        static bool planFromKnob(int dist, TrackDriveAudioCandidate::Plan& out)
        {
            return dist >= 0 && dist <= knobMax && plan(2 * dist, out);
        }
    };
}
