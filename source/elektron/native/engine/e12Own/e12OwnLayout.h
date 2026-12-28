#pragma once
// FNA's own E12 sample layout: 21 descriptor entries [start word address, length in 12-bit samples, 0]. Layout parameters, not audio: the start label
// and the length of each slot equal the factory slot's, so the E12 voices' START law and retrigger arithmetic (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)) are unchanged. The
// length of a slot is its sample's two codes per word plus the zero padding record that follows every sample (153 words). Available in every
// build variant (the independent build has no other source for these numbers).
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::e12own
{
    inline constexpr std::array<int32_t, 63> layout
    {
        1064378, 8432, 0, 1068730, 7994, 0, 1072863, 5866,
        0, 1075932, 57320, 0, 1104728, 12242, 0, 1110985,
        2516, 0, 1112379, 3236, 0, 1114133, 11034, 0,
        1119786, 32532, 0, 1136188, 54334, 0, 1163491, 53076,
        0, 1190165, 4602, 0, 1192602, 32910, 0, 1209193,
        2258, 0, 1210458, 4112, 0, 1212650, 15236, 0,
        1220404, 7918, 0, 1224499, 11914, 0, 1230592, 14028,
        0, 1237742, 43784, 0, 1259770, 12552, 0,
    };
}
