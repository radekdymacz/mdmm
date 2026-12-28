#pragma once
// The track maximum and a fixed-size set of tracks (docs/HOSTING.md (Track editions)). 128 tracks everywhere except the phone (Radek, 2026-10-28);
// the running count (8, 16, 32, 64 or 128) is chosen at prepare and storage is sized for the maximum, so no render path allocates.
// TrackMask replaces the uint64_t "bit n = track n" masks (mutes, taps, trig feeds, step masks); it is plain data for the audio thread.
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    constexpr size_t maxTrackCount = 128;
    constexpr bool validTrackCount(const size_t n) { return n == 8 || n == 16 || n == 32 || n == 64 || n == 128; }

    struct TrackMask
    {
        static constexpr size_t words = (maxTrackCount + 63) / 64;
        std::array<uint64_t, words> w{};

        constexpr TrackMask() = default;
        // The old 64-bit form: tracks 0..63 (tests and the two-word host ABIs build the rest with word()).
        constexpr TrackMask(const uint64_t low) : w{} { w[0] = low; }
        constexpr void set(const size_t track) { if(track < maxTrackCount) w[track / 64] |= uint64_t{1} << (track % 64); }
        constexpr void clear(const size_t track) { if(track < maxTrackCount) w[track / 64] &= ~(uint64_t{1} << (track % 64)); }
        constexpr void assign(const size_t track, const bool on) { if(on) set(track); else clear(track); }
        [[nodiscard]] constexpr bool test(const size_t track) const { return track < maxTrackCount && ((w[track / 64] >> (track % 64)) & 1u) != 0; }
        [[nodiscard]] constexpr bool any() const { for(const auto v : w) if(v) return true; return false; }
        [[nodiscard]] constexpr bool none() const { return !any(); }
        constexpr void reset() { for(auto& v : w) v = 0; }
        [[nodiscard]] constexpr uint64_t word(const size_t i) const { return i < words ? w[i] : 0; }
        constexpr void setWord(const size_t i, const uint64_t v) { if(i < words) w[i] = v; }
        constexpr TrackMask& operator|=(const TrackMask& o) { for(size_t i = 0; i < words; ++i) w[i] |= o.w[i]; return *this; }
        constexpr TrackMask& operator&=(const TrackMask& o) { for(size_t i = 0; i < words; ++i) w[i] &= o.w[i]; return *this; }
        [[nodiscard]] constexpr bool operator==(const TrackMask& o) const { for(size_t i = 0; i < words; ++i) if(w[i] != o.w[i]) return false; return true; }
        [[nodiscard]] constexpr bool operator!=(const TrackMask& o) const { return !(*this == o); }
    };
}
