#pragma once

#include "fnaMmDsp.h"

#include <array>
#include <cstddef>
#include <cstdint>

// The per-track record of a Monomachine synthesis machine as the DSP2 firmware keeps it (docs/MACHINES.md (Machine status map)): two parallel
// 24-bit word memories, X and Y, addressed by a signed offset from the record pointer. The CPU writes the control words
// (negative offsets and y 0..0xb), the voice routine owns the rest. The machine models in fnaMm*.h operate on this
// record and nothing else, which makes every state word comparable with the original after every block.
namespace fna::mm
{
    struct Record
    {
        static constexpr int first = -0x28;                 // lowest offset used by a machine (the CPU block starts here)
        static constexpr int count = 0x100;                 // one track slot
        std::array<int32_t, count> xs{}, ys{};
        // The float voices' own state (fnaMm*Float.h, the product path since 2026-10-31): filter histories and phases that have no word in the original's
        // record. Not compared by operator== (the oracle path never touches it); cleared with the record.
        static constexpr size_t floatCount = 128;
        alignas(16) std::array<float, floatCount> fs{};

        int32_t& x(const int offset) { return xs[size_t(offset - first)]; }
        int32_t& y(const int offset) { return ys[size_t(offset - first)]; }
        [[nodiscard]] int32_t x(const int offset) const { return xs[size_t(offset - first)]; }
        [[nodiscard]] int32_t y(const int offset) const { return ys[size_t(offset - first)]; }
        // "l:" access: x is the high word, y the (unsigned) low word of a 48-bit pair.
        [[nodiscard]] Acc pair(const int offset) const { return fromPair(x(offset), uint32_t(y(offset)) & 0xffffff); }
        void putPair(const int offset, const Acc a)
        {
            const Pair p = limitPairWords(a);
            x(offset) = p.high;
            y(offset) = wrap24(p.low);
        }
        // "move a1,x / a0,y" without the limiter.
        void putPairRaw(const int offset, const Acc a) { x(offset) = a1(a); y(offset) = wrap24(a0(a)); }
        void setWord(const int offset, const int32_t xw, const int32_t yw) { x(offset) = wrap24(xw); y(offset) = wrap24(yw); }
        void clear() { xs.fill(0); ys.fill(0); fs.fill(0.0f); }
        [[nodiscard]] bool operator==(const Record& o) const { return xs == o.xs && ys == o.ys; }
    };

    // The voice routine's result: 16 mono samples, written twice each (left, right) as 32 words.
    constexpr size_t blockFrames = 16, blockWords = 32;
    using WordBlock = std::array<int32_t, blockWords>;
}
