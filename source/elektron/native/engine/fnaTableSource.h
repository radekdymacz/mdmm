#pragma once

#include "fnaTableSourceKind.h"
#include "fnaTrackDriveAudioCandidate.h"
#include "fnaTrackEqControlCandidate.h"
#include "romTables/driveInputGain.h"
#include "romTables/driveOutputGain.h"
#include "romTables/eqOffsetPoleAngle.h"
#include "romTables/eqOffsetPoleRadius.h"
#include "romTables/eqOffsetZeroAngle.h"
#include "romTables/eqOffsetZeroRadius.h"
#include "romTables/eqScalarAngle.h"
#include "romTables/eqScalarRadius.h"
#include "romTables/filterOffsetAngle.h"
#include "romTables/filterOffsetRadius.h"
#include "romTables/filterScalarAngle.h"
#include "romTables/filterScalarRadius.h"
#include "romTables/trxBdWindowT1.h"
#include "romTables/trxBdWindowT2.h"

#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent consumers of the original tables. Only table lookup lives here; the arithmetic that
    // follows (TrackEqControlCandidate, TrackDriveAudioCandidate, TrxBdCandidate) is shared by both sources.

    // Track EQ: scalars (x, y, u, v) = pole cosine, pole radius, zero cosine, zero radius.
    //   index_x = F + offsetPoleAngle[g], index_y = F + offsetPoleRadius[g],
    //   index_u = F + offsetZeroAngle[g], index_v = F + offsetZeroRadius[g]
    // with F the frequency index (published EQF word / 8) and g the gain (EQG word / 128). The angle
    // family is x/u, the radius family y/v. An index outside the stored range (not reachable from any
    // knob position) uses the nearest stored end.
    class TrackEqOriginalScalars
    {
    public:
        static constexpr int frequencyIndexMax = 2047;
        static constexpr int gainMax = 127;

        static bool scalarsFromIndices(const int frequencyIndex, const int gain, TrackEqControlCandidate::Scalars& out)
        {
            if(frequencyIndex < 0 || frequencyIndex > frequencyIndexMax || gain < 0 || gain > gainMax) return false;
            const auto g = static_cast<size_t>(gain);
            out = {angle(frequencyIndex + romTables::eqOffsetPoleAngle[g]), radius(frequencyIndex + romTables::eqOffsetPoleRadius[g]),
                   angle(frequencyIndex + romTables::eqOffsetZeroAngle[g]), radius(frequencyIndex + romTables::eqOffsetZeroRadius[g])};
            return true;
        }
        // Nominal knobs: the control word is 128 * knob, so F = 16 * EQF.
        static bool scalars(const int eqf, const int eqg, TrackEqControlCandidate::Scalars& out)
        {
            return eqf >= 0 && eqf <= 127 && scalarsFromIndices(16 * eqf, eqg, out);
        }
        static bool coefficientsFromIndices(const int frequencyIndex, const int gain, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalarsFromIndices(frequencyIndex, gain, s) && TrackEqControlCandidate::generate(s, out);
        }
        static bool coefficients(const int eqf, const int eqg, TrackEqAudioCandidate::Coefficients& out)
        {
            TrackEqControlCandidate::Scalars s;
            return scalars(eqf, eqg, s) && TrackEqControlCandidate::generate(s, out);
        }

    private:
        static int32_t angle(const int index)
        {
            return pick(romTables::eqScalarAngle.data(), romTables::eqScalarAngleCount, romTables::eqScalarAngleFirstIndex, index);
        }
        static int32_t radius(const int index)
        {
            return pick(romTables::eqScalarRadius.data(), romTables::eqScalarRadiusCount, romTables::eqScalarRadiusFirstIndex, index);
        }
        static int32_t pick(const int32_t* table, const size_t count, const int first, int index)
        {
            const int last = first + static_cast<int>(count) - 1;
            index = index < first ? first : index > last ? last : index;
            return table[index - first];
        }
    };


    // Track filter: both edges read the pole cosine and pole radius from two scalar families at the edge's
    // frequency index plus a resonance-dependent offset (FLTQ = resonance 0..127):
    //   cosine = angle[index + offsetAngle[resonance]],  radius = radius[index + offsetRadius[resonance]]
    // The index may be negative (the offsets reach -682 and -428) and both families store those words. The
    // coefficient arithmetic that follows (FilterControlCandidate::fromScalars) is the product's own and is
    // shared by both sources. An index outside the stored range (not reachable from any control word) uses the
    // nearest stored end.
    class TrackFilterOriginalScalars
    {
    public:
        static constexpr int resonanceMax = 127;

        static bool offsets(const unsigned resonance, int& angle, int& radius)
        {
            if(resonance > resonanceMax) return false;
            angle = romTables::filterOffsetAngle[resonance];
            radius = romTables::filterOffsetRadius[resonance];
            return true;
        }
        // Frequency index 0..2047, resonance 0..127 (already suppressed by the caller where the edge suppresses it).
        static bool scalars(const unsigned index, const unsigned resonance, int32_t& cosine, int32_t& radius)
        {
            int angleOffset = 0, radiusOffset = 0;
            if(index > 2047 || !offsets(resonance, angleOffset, radiusOffset)) return false;
            cosine = pick(romTables::filterScalarAngle.data(), romTables::filterScalarAngleCount,
                          romTables::filterScalarAngleFirstIndex, int(index) + angleOffset);
            radius = pick(romTables::filterScalarRadius.data(), romTables::filterScalarRadiusCount,
                          romTables::filterScalarRadiusFirstIndex, int(index) + radiusOffset);
            return true;
        }

    private:
        static int32_t pick(const int32_t* table, const size_t count, const int first, int index)
        {
            const int last = first + static_cast<int>(count) - 1;
            index = index < first ? first : index > last ? last : index;
            return table[index - first];
        }
    };

    // Track drive: input and output gain words by bucket = DIST word / 64 (0..255).
    class TrackDriveOriginalGains
    {
    public:
        static constexpr int bucketCount = 256;

        static bool plan(const int bucket, TrackDriveAudioCandidate::Plan& out)
        {
            if(bucket < 0 || bucket >= bucketCount) return false;
            out.inputGain = romTables::driveInputGain[static_cast<size_t>(bucket)];
            out.outputGain = romTables::driveOutputGain[static_cast<size_t>(bucket)];
            return true;
        }
        // Nominal knob: word 128 * k, bucket 2k.
        static bool planFromKnob(const int dist, TrackDriveAudioCandidate::Plan& out)
        {
            return dist >= 0 && dist <= 127 && plan(2 * dist, out);
        }
    };

    // TRX-BD transient windows, 288 words each.
    struct TrxBdOriginalWindows
    {
        static constexpr size_t length = 288;
        static_assert(romTables::trxBdWindowT1Count == length && romTables::trxBdWindowT2Count == length);
        static const int32_t* t1() { return romTables::trxBdWindowT1.data(); }
        static const int32_t* t2() { return romTables::trxBdWindowT2.data(); }
    };
}
