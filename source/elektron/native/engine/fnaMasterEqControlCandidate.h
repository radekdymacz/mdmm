#pragma once

#include "fnaMasterEqCandidate.h"
#include "fnaTableSourceKind.h"
#include "romTables/masterEqGain.h"
#include "romTables/masterEqHigh.h"
#include "romTables/masterEqLow.h"
#include "romTables/masterEqPeakFrequency.h"
#include "romTables/masterEqPeakGain.h"
#include "romTables/masterEqPeakWidth.h"
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Control conversion for the isolated original-derived master EQ. The lookup families come from the
    // original machine's tables (TableSource::Original, engine/romTables/masterEq*.h, docs/ROM-TABLES.md)
    // or from the inferred analytical laws below (TableSource::Fna, the table-free alternative, exhaustively
    // checked against all reachable entries); CPU/DSP integer ordering is measured separately.
    // See MD-MASTER-EQ-COEFFICIENTS.md. No live smoothing or host integration.
    class MasterEqControlCandidate
    {
    public:
        enum class Family { LowFrequency, HighFrequency, Gain, PeakFrequency, PeakWidth, PeakGain };
        using CurrentControls = std::array<uint16_t, 8>; // LF, LG, HF, HG, PF, PG, PQ, GAIN.
        using PanelControls = std::array<uint8_t, 8>;

        static bool generate(Family family, unsigned index, int32_t& output)
        {
            if(index >= (family == Family::PeakGain ? 64u : 128u)) return false;
            constexpr double pi = 3.1415926535897932384626433832795;
            const double position = double(index) / 127.0;
            double value;
            switch(family)
            {
            case Family::LowFrequency:
                value = 65536.0 * std::tan(pi * 35.0 * std::pow(4.0, position) / 44100.0); break;
            case Family::HighFrequency:
                value = 65536.0 * std::tan(pi * 6000.0 * std::pow(3.0, position) / 44100.0); break;
            case Family::Gain:
                value = 65536.0 * std::pow(10.0, (30.0 * position - 15.0) / 20.0); break;
            case Family::PeakFrequency:
                value = 524288.0 * std::tan(pi * 60.0 * std::pow(250.0, position) / 44100.0); break;
            case Family::PeakWidth:
                value = 8388608.0 / (16.0 * (0.3 + 9.7 * position)); break;
            case Family::PeakGain:
                value = 524288.0 * std::pow(10.0, 16.0 * double(index) / 63.0 / 20.0); break;
            default: return false;
            }
            output = static_cast<int32_t>(std::floor(value + 0.5));
            return true;
        }

        // One lookup family entry from the chosen source. Out-of-range indices are refused.
        static bool lookup(const TableSource source, const Family family, const unsigned index, int32_t& output)
        {
            if(source == TableSource::Fna) return generate(family, index, output);
            if(index >= (family == Family::PeakGain ? 64u : 128u)) return false;
            switch(family)
            {
            case Family::LowFrequency: output = romTables::masterEqLow[index]; break;
            case Family::HighFrequency: output = romTables::masterEqHigh[index]; break;
            case Family::Gain: output = romTables::masterEqGain[index]; break;
            case Family::PeakFrequency: output = romTables::masterEqPeakFrequency[index]; break;
            case Family::PeakWidth: output = romTables::masterEqPeakWidth[index]; break;
            case Family::PeakGain: output = romTables::masterEqPeakGain[index]; break;
            default: return false;
            }
            return true;
        }

        // Converts actual CPU current words. This deliberately does not invent a
        // CPU smoothing cadence; callers own the timing of current-word changes.
        // Coefficient design uses transcendental functions (Fna source) or table reads
        // (Original source): call on control changes outside the sample loop, then
        // pass bounded coefficients to DSP.
        static bool convert(const CurrentControls& p, MasterEqCandidate::Controls& output,
                            const TableSource source = TableSource::Fna)
        {
            for(auto value : p) if(value > 16383) return false;
            int32_t lf = 0, lg = 0, hf = 0, hg = 0, pf = 0, pq = 0, pg = 0;
            lookup(source, Family::LowFrequency, p[0] / 128, lf);
            lookup(source, Family::Gain, p[1] / 128, lg);
            lookup(source, Family::HighFrequency, p[2] / 128, hf);
            lookup(source, Family::Gain, p[3] / 128, hg);
            lookup(source, Family::PeakFrequency, p[4] / 128, pf);
            lookup(source, Family::PeakWidth, p[6] / 128, pq);
            lookup(source, Family::PeakGain, p[5] > 8191 ? (p[5] - 8192) / 128 : 63 - p[5] / 128, pg);
            if(p[5] <= 8191) pg = -pg;

            MasterEqCandidate::Controls next;
            const int64_t lowQ = p[1] > 8191
                ? wrap32(int64_t(lf) * 32768 - 2147483648LL) / wrap32(lf + 65536LL)
                : wrap32(int64_t(lf - lg) * 32768) / wrap32(int64_t(lf) + lg);
            const int64_t low = wrap32(floorDivide(lg - 65536LL, 1024) *
                                      (floorDivide(lowQ, 4) + 8192));
            next.first = {word24(low + 2097152), word24(low + lowQ * 64),
                          word24(2147483904LL - lowQ * 256)};

            int64_t highQ;
            if(p[3] > 8191)
                highQ = wrap32(int64_t(hf) * 8192 - 536870912) / wrap32(hf + 65536LL);
            else
            {
                const int64_t v = wrap32((hg / 4096LL) * (hf / 16LL));
                highQ = wrap32(v * 8192 - 536870912) / wrap32(v + 65536);
            }
            const int64_t highGain = floorDivide(hg - 65536LL, 1024);
            next.second = {word24(highGain * (8192 - highQ) + 2097152),
                           word24(highGain * (highQ - 8192) + highQ * 256),
                           word24(1024 - highQ * 1024)};
            next.gain = int32_t(uint32_t(p[7]) * uint32_t(p[7]) / 32);
            if(!deriveBell(pq, pf, pg, next.bell)) return false;
            output = next;
            return true;
        }

        // Exact nominal 7-bit position. A moving original CPU control can have
        // residual fractional bits; use convert() with captured current words
        // when comparing those transitions instead of assuming nominal values.
        static bool convertPanel(const PanelControls& p, MasterEqCandidate::Controls& output,
                                 const TableSource source = TableSource::Fna)
        {
            CurrentControls current{};
            for(unsigned i = 0; i < p.size(); ++i)
            {
                if(p[i] > 127) return false;
                current[i] = uint16_t(p[i]) * 128;
            }
            return convert(current, output, source);
        }

        static bool deriveBell(int32_t width, int32_t frequency, int32_t gain,
                               std::array<int32_t, 5>& output)
        {
            constexpr int64_t q = 8388608;
            if(width < 0 || width >= q || frequency < 0 || frequency >= q || gain <= -q || gain >= q)
                return false;
            const int64_t f = frequency;
            const int64_t magnitude = gain < 0 ? -int64_t(gain) : int64_t(gain);
            const int64_t adjustedWidth = saturateWord(16 * magnitude * width / q);
            const int64_t denominatorWidth = gain < 0 ? adjustedWidth : width;
            const int64_t numeratorWidth = gain < 0 ? width : adjustedWidth;
            const int64_t denominator = saturateWord(32768 + (f * f + denominatorWidth * f) / q);
            if(denominator <= 32768) return false; // Excludes unsupported divider boundary.
            const int64_t inverse = (32768 * q) / denominator;
            const int64_t plus = saturateWord(32768 + floorDivide(f * f + numeratorWidth * f, q));
            const int64_t minus = saturateWord(32768 + floorDivide(f * f - numeratorWidth * f, q));
            const int64_t middle = saturateWord(-32768 + f * f / q);
            const int64_t feedback = saturateWord(-32768 + floorDivide(denominatorWidth * f - f * f, q));
            output = {saturateWord(floorDivide(16 * plus * inverse, q)),
                      saturateWord(floorDivide(32 * middle * inverse, q)),
                      saturateWord(floorDivide(16 * minus * inverse, q)),
                      saturateWord(floorDivide(-256 * middle * inverse, q)),
                      saturateWord(floorDivide(128 * feedback * inverse, q))};
            return true;
        }

    private:
        static int64_t floorDivide(int64_t value, int64_t divisor)
        {
            const int64_t quotient = value / divisor;
            return quotient - (value < 0 && value % divisor != 0 ? 1 : 0);
        }
        static int64_t wrap32(int64_t value)
        {
            const uint64_t bits = uint64_t(value) & 0xffffffffULL;
            return bits >= 0x80000000ULL ? int64_t(bits) - 4294967296LL : int64_t(bits);
        }
        static int32_t word24(int64_t value)
        {
            const uint64_t bits = uint64_t(value) & 0xffffffULL;
            return int32_t(bits >= 0x800000ULL ? int64_t(bits) - 16777216LL : int64_t(bits));
        }
        static int32_t saturateWord(int64_t value)
        {
            return int32_t(std::clamp<int64_t>(value, -8388608, 8388607));
        }
    };
}
