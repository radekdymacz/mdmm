#pragma once

#include "fnaTableSource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Isolated 44.1 kHz coefficient preparation; not a live filter or audio path.
    // Scalar-word arithmetic is independently verified against original DSP.
    // The scalar/offset words come from one of two sources (docs/ROM-TABLES.md): the original lookup
    // tables (TableSource::Original, TrackFilterOriginalScalars: exact against the original control routine)
    // or the table-free inferred law (TableSource::Fna: the cosine family exact, the radius family within one word).
    class FilterControlCandidate
    {
    public:
        enum class Edge { Upper, Lower };
        struct Plan
        {
            // Integer Q23 units, ordered feedback2, feedback1, forward.
            // Keep wide targets separate: transition deltas precede word limiting.
            std::array<int64_t, 3> wide{};
            std::array<int32_t, 3> stored{};
        };
        static constexpr int64_t scale = int64_t(1) << 23;

        static bool fromScalars(Edge edge, int32_t cosine, int32_t radius, Plan& output)
        {
            if(!validEdge(edge) || cosine < -scale || cosine >= scale || radius < 0 || radius >= scale)
                return false;
            const int64_t xy = int64_t(cosine) * radius;
            const int64_t yy = int64_t(radius) * radius;
            Plan next;
            next.wide[0] = floorDivide(-yy, scale);
            next.stored[0] = word(next.wide[0]);
            if(edge == Edge::Upper)
            {
                next.wide[1] = floorDivide(2 * xy, scale) - scale;
                // The original uses the stored feedback2 here, not ideal radius².
                next.wide[2] = floorDivide(scale * scale - 2 * xy - int64_t(next.stored[0]) * scale, scale);
            }
            else
            {
                next.wide[1] = floorDivide(xy, scale) - scale / 2;
                next.wide[2] = floorDivide(scale * scale + 2 * xy + yy, 8 * scale);
            }
            next.stored[1] = word(next.wide[1]);
            next.stored[2] = word(next.wide[2]);
            output = next;
            return true;
        }

        // One globally constrained hypothesis; no reference arrays or per-Q fixes.
        // Matches observed indices, but does not recover their original generator.
        static bool offsets(unsigned resonance, int& angle, int& radius)
        {
            if(resonance > 127) return false;
            const double damping = .9980014 * std::exp(-.01362877 * resonance);
            const double k = std::log(4000.0) / 2048.0;
            const int nextAngle = static_cast<int>(std::round(std::log(std::sqrt(1 - damping * damping)) / k));
            const int nextRadius = static_cast<int>(std::round(std::log(damping) / k));
            angle = nextAngle;
            radius = nextRadius;
            return true;
        }

        // Original source: scalar words read from the original tables (fnaTableSource.h), then the exact
        // scalar-to-target arithmetic. Same index/resonance domain as generateEdge.
        static bool generateEdgeFromTables(Edge edge, unsigned index, unsigned resonance, Plan& output)
        {
            int32_t cosine = 0, radius = 0;
            return validEdge(edge) && index <= 2047 && resonance <= 127 &&
                   TrackFilterOriginalScalars::scalars(index, resonance, cosine, radius) &&
                   fromScalars(edge, cosine, radius, output);
        }

        // Control-rate approximation at the reference rate only. Signed effective
        // indices below zero are intentional; clamping would change low cutoffs.
        // The cosine family is exact (all words of the original table equal it); the radius family differs in one word (index 184), so the targets are
        // within one word of the original's apart from that.
        static bool generateEdge(Edge edge, unsigned index, unsigned resonance, Plan& output)
        {
            if(!validEdge(edge) || index > 2047 || resonance > 127) return false;
            int angleOffset = 0, radiusOffset = 0;
            offsets(resonance, angleOffset, radiusOffset);
            const double k = std::log(4000.0) / 2048.0;
            constexpr double angularBase = 6.283185307179586476925286766559 * 5.0 / 44100.0;
            const double angle = angularBase * std::exp(k * (static_cast<int>(index) + angleOffset));
            const double decay = angularBase * std::exp(k * (static_cast<int>(index) + radiusOffset));
            // the cosine word is round((2^23 - 1) cos w): all 2,726 words of the original table equal it (an earlier version truncated 2^23 cos w)
            const auto cosine = word(static_cast<int64_t>(std::floor(std::cos(angle) * double(scale - 1) + .5)));
            const auto radius = word(static_cast<int64_t>(std::floor(std::exp(-decay) * scale + .5)));
            return fromScalars(edge, cosine, radius, output);
        }

        // Raw DSP current words: frequency, width, resonance. Their nominal
        // 7-bit knob convention and CPU publication cadence are separate gates.
        static bool convert(const std::array<uint16_t, 3>& controls, Plan& lower, Plan& upper,
                            const TableSource source = TableSource::Fna)
        {
            for(auto value : controls) if(value > 16383) return false;
            // Words between the knob positions (the control clock's smoothed values) follow the original routine, measured on arbitrary
            // words (docs/DSP-MD.md (MD chain with a real machine source: review record (audit gap 2; gaps 6, 7, 9 in part))): the upper index is the sum of the two words shifted once, not the sum of two
            // shifted words, and the lower resonance is cut only by a frequency word of exactly zero.
            const unsigned lowerIndex = controls[0] / 8;
            const unsigned widthIndex = controls[1] / 8;
            const unsigned upperIndex = std::min(2047u, (unsigned(controls[0]) + unsigned(controls[1])) / 8);
            const unsigned resonance = controls[2] / 128;
            Plan nextLower, nextUpper;
            const bool original = source == TableSource::Original;
            const unsigned lowerResonance = controls[0] == 0 ? 0 : resonance;
            const unsigned upperResonance = widthIndex >= 2031 ? 0 : resonance;
            if(original ? !generateEdgeFromTables(Edge::Lower, lowerIndex, lowerResonance, nextLower) ||
                          !generateEdgeFromTables(Edge::Upper, upperIndex, upperResonance, nextUpper)
                        : !generateEdge(Edge::Lower, lowerIndex, lowerResonance, nextLower) ||
                          !generateEdge(Edge::Upper, upperIndex, upperResonance, nextUpper))
                return false;
            lower = nextLower;
            upper = nextUpper;
            return true;
        }

    private:
        static bool validEdge(Edge edge) { return edge == Edge::Upper || edge == Edge::Lower; }
        static int64_t floorDivide(int64_t value, int64_t denominator)
        {
            return value / denominator - (value < 0 && value % denominator != 0 ? 1 : 0);
        }
        static int32_t word(int64_t value)
        {
            return static_cast<int32_t>(std::clamp(value, -scale, scale - 1));
        }
    };
}
