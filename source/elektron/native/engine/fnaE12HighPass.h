#pragma once

#include "fnaE12Core.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::e12play
{
    // The resonant second-order high-pass that ends the render of the single-sample and the pair machines (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "The high-pass"). It is the
    // one stage those two voices have in common after the gain: the single-sample machines derive the feed-forward taps from the pole pair, the pair
    // machines fix them (a gain of one half). Its state lives in the voice record (`FilterWords`), its coefficients come from the Q index (record word y4) and
    // the cut-off position (y5) through two index tables and two maps of the E12 tables.
    struct FilterWords
    {
        static constexpr size_t qIndex = 0x04, cutoffIndex = 0x05, outputSecond = 0x17, outputHigh = 0x18, inputPrevious = 0x19, inputSecond = 0x1a, outputLow = 0x1b;
    };

    // The five coefficients (1.0 = 2^23): r and theta are the radius and the angle of the pole pair, r^2 = -outputSecond, r cos(theta) = outputPrevious + 1/2;
    // the feed-forward taps are inputSecond = inputCurrent = k and inputPrevious = -2k.
    struct HighPassCoefficients { int32_t outputSecond = 0, outputPrevious = 0, inputSecond = 0, inputPrevious = 0, inputCurrent = 0; };

    // The pole pair for a Q index (the HPQ word, 0..127) and a cut-off position (the HP word, 50..2047 from the writers): with p = sqrt(1/2) r and
    // q = sqrt(1/2) r cos(theta) from the two maps, outputSecond = -4 p p and outputPrevious = 4 p q - 1/2. An index outside the tables sets `outside` and
    // reads zero. The feed-forward taps are left at zero.
    inline HighPassCoefficients poles(const E12FnaTables::View& tables, const int32_t qIndex, const int32_t cutoff, bool& outside, int64_t& doubleQ, int64_t& doubleP)
    {
        using namespace trxArith;
        int32_t offset1 = 0, offset2 = 0, q = 0, p = 0;
        if(qIndex < 0 || qIndex >= int32_t(E12FnaTables::filterOffsetLength)) outside = true;
        else { offset1 = tables.filterOffset1[qIndex]; offset2 = tables.filterOffset2[qIndex]; }
        const int64_t indexQ = 2048 + int64_t(cutoff) + offset1, indexP = 2048 + int64_t(cutoff) + offset2;
        if(indexQ < 0 || indexQ >= int64_t(E12FnaTables::filterMapLength) || indexP < 0 || indexP >= int64_t(E12FnaTables::filterMapLength)) outside = true;
        else { q = tables.filterMapQ[indexQ]; p = tables.filterMapP[indexP]; }
        doubleQ = 2 * mpy(p, q);    // 4 p q
        doubleP = -2 * mpy(p, p);   // -4 p p
        HighPassCoefficients c;
        c.outputSecond = lim(doubleP);
        c.outputPrevious = std::clamp<int32_t>(lim(doubleQ) - 0x400000, minimumWord, maximumWord);
        return c;
    }

    // The single-sample machines: k = 1/4 + (1 + 2 r cos(theta) + r^2) / 16 from the pole pair.
    inline HighPassCoefficients singleHighPassCoefficients(const E12FnaTables::View& tables, const int32_t qIndex, const int32_t cutoff, bool& outside)
    {
        using namespace trxArith;
        int64_t doubleQ = 0, doubleP = 0;
        HighPassCoefficients c = poles(tables, qIndex, cutoff, outside, doubleQ, doubleP);
        int64_t a = 2 * doubleQ;                 // 8 p q
        a = a - doubleP + up24(0x7fffff);
        a >>= 3;
        a += up24(0x400000);
        a >>= 1;
        const int32_t k = lim(a);
        c.inputSecond = k;
        c.inputPrevious = lim(2 * mpy(-0x800000, k));
        c.inputCurrent = k;
        return c;
    }

    // The pair machines: the same pole pair, the feed-forward gain is the constant 1/2 (k = 0x400000, -2k = -0x800000).
    inline HighPassCoefficients pairHighPassCoefficients(const E12FnaTables::View& tables, const int32_t qIndex, const int32_t cutoff, bool& outside)
    {
        int64_t doubleQ = 0, doubleP = 0;
        HighPassCoefficients c = poles(tables, qIndex, cutoff, outside, doubleQ, doubleP);
        c.inputSecond = 0x400000;
        c.inputPrevious = -0x800000;
        c.inputCurrent = 0x400000;
        return c;
    }

    // Recursion with the running 56-bit accumulator acc (the previous output in full precision):
    //   acc += c78 out[n-2] + 2 c79 out[n-1] + k in[n-2] - 2k in[n-1] + k in[n],   out[n] = limit(acc)
    //   = 2 r cos(theta) out[n-1] - r^2 out[n-2] + k (in[n] - 2 in[n-1] + in[n-2]).
    // The stored outputs are the 48-bit saturated accumulator; their high words are the delayed taps of the following outputs. Reads and rewrites the
    // five filter words of the record.
    inline void highPassRun(Record& r, const HighPassCoefficients& co, const std::array<int32_t, blockLength>& in, std::array<int32_t, blockLength>& output)
    {
        using namespace trxArith;
        const int32_t c78 = co.outputSecond, c79 = co.outputPrevious, c7b = co.inputPrevious, k = co.inputSecond;

        // taps: history (output n-2, output n-1, input n-2, input n-1), then this block's inputs; the stores of the outputs overwrite the input slots
        // behind the read position, exactly as the delayed taps need them
        std::array<int32_t, 4 + blockLength> x{};
        x[0] = r[FilterWords::outputSecond]; x[1] = r[FilterWords::outputHigh]; x[2] = r[FilterWords::inputSecond]; x[3] = r[FilterWords::inputPrevious];
        for(size_t j = 0; j < blockLength; ++j) x[4 + j] = in[j];
        const int32_t lastInput = x[4 + blockLength - 1], lastInputSecond = x[4 + blockLength - 2];
        int64_t acc = (int64_t(r[FilterWords::outputHigh]) * 16777216) | (int64_t(r[FilterWords::outputLow]) & 0xffffff);
        int32_t storedHigh = 0, storedLow = 0;
        for(size_t j = 0; j < blockLength; ++j)
        {
            acc = wrap56(acc + mpy(x[j], c78));
            acc = wrap56(acc + mpy(x[1 + j], c79));
            acc = wrap56(acc + mpy(x[1 + j], c79));
            acc = wrap56(acc + mpy(x[2 + j], k));
            acc = wrap56(acc + mpy(x[3 + j], c7b));
            acc = wrap56(acc + mpy(x[4 + j], k));
            if(acc > (int64_t(1) << 47) - 1) { storedHigh = 0x7fffff; storedLow = 0xffffff; }
            else if(acc < -(int64_t(1) << 47)) { storedHigh = -0x800000; storedLow = 0; }
            else { storedHigh = int32_t(acc >> 24); storedLow = int32_t(acc & 0xffffff); }
            x[2 + j] = storedHigh;
            output[j] = lim(acc);
        }
        r[FilterWords::outputSecond] = x[blockLength];
        r[FilterWords::outputHigh] = storedHigh;
        r[FilterWords::outputLow] = wrap24(storedLow);
        r[FilterWords::inputSecond] = lastInputSecond;
        r[FilterWords::inputPrevious] = lastInput;
    }

    // The float high-pass (the product path): the same recursion, y[j] = sat(acc_j), acc_j = acc_{j-1} + c78 y[j-2] + 2 c79 y[j-1] + k x[j-2] + c7b x[j-1] + k x[j],
    // with the five coefficients as words / 2^23. The accumulator runs in double (poles near the unit circle ring for seconds) and is limited to the
    // original's 48-bit store at the end of the block (a limit inside a block feeds back through y, as in the original). No state is shared with another
    // machine: the record's filter words are left alone.
    struct HighPassFloat
    {
        double acc = 0.0, y1 = 0.0, y2 = 0.0;
        float x1 = 0.0f, x2 = 0.0f;
        void clear() { *this = {}; }
        void run(const HighPassCoefficients& co, const float* __restrict in, float* __restrict out)
        {
            const double a78 = mdvoice::wordD(co.outputSecond), a79 = 2.0 * mdvoice::wordD(co.outputPrevious);
            const float k = mdvoice::word(co.inputSecond), c7b = mdvoice::word(co.inputPrevious);
            alignas(16) float drive[blockLength];
            drive[0] = k * (in[0] + x2) + c7b * x1;
            drive[1] = k * (in[1] + x1) + c7b * in[0];
            for(size_t j = 2; j < blockLength; ++j) drive[j] = k * (in[j] + in[j - 2]) + c7b * in[j - 1];
            double a = acc, p1 = y1, p2 = y2;
            for(size_t j = 0; j < blockLength; ++j)
            {
                a += a78 * p2 + a79 * p1 + double(drive[j]);
                p2 = p1;
                p1 = mdvoice::satD(a);
                out[j] = float(p1);
            }
            x1 = in[blockLength - 1]; x2 = in[blockLength - 2];
            a = mdvoice::satD(a);
            mdvoice::flush(a); mdvoice::flush(p1); mdvoice::flush(p2);
            acc = a; y1 = p1; y2 = p2;
        }
    };
}
