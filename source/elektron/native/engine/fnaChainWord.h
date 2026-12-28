#pragma once
// Every stage swappable (docs/MODULAR-CHAIN.md 11b): the stage-bypass command word, shared by the core codec, the Applier and the engine tests.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The stage-bypass command word (capability parameter stage-bypass): mask (5 bits) + 32 * the MD stage order (0..23, C5) + 768 * the node split (11b: 4 x 3 bits,
    // TrackParameters::nodesBefore) + 768 * 4096 * the Monomachine groups out (11b: 5 bits, MmMachineCandidate::Raw::chainBypass). A word below 768 is the C5 word unchanged.
    namespace chainword
    {
        constexpr uint32_t orderSpan = 768, splitSpan = 4096, maximum = orderSpan * splitSpan * 32u - 1u;
        struct Fields { uint8_t mask = 0, order = 0, mmBypass = 0; std::array<uint8_t, 4> before{}; };
        constexpr Fields unpack(const uint32_t word)
        {
            Fields f;
            const uint32_t low = word % orderSpan, high = word / orderSpan;
            f.mask = uint8_t(low & 31u);
            f.order = uint8_t(low >> 5);
            for(size_t k = 0; k < 4; ++k) f.before[k] = uint8_t(((high % splitSpan) >> (3 * k)) & 7u);
            f.mmBypass = uint8_t((high / splitSpan) & 31u);
            return f;
        }
        constexpr uint32_t pack(const Fields& f)
        {
            uint32_t split = 0;
            for(size_t k = 0; k < 4; ++k) split |= uint32_t(f.before[k] & 7u) << (3 * k);
            return uint32_t(f.mask & 31u) + 32u * f.order + orderSpan * (split + splitSpan * uint32_t(f.mmBypass & 31u));
        }
        // a split is valid when it does not decrease
        constexpr bool valid(const uint32_t word)
        {
            if(word > maximum) return false;
            const Fields f = unpack(word);
            if(f.order >= 24) return false;
            for(size_t k = 1; k < 4; ++k) if(f.before[k] < f.before[k - 1]) return false;
            return true;
        }
    }
}
