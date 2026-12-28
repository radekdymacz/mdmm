#pragma once

// A small FLAC codec for the native hosts' sample embedding (docs/STREAMING.md S8, owner decision O1 = B): mono 16-bit, any rate 8 kHz .. 192 kHz. The encoder writes a standard
// FLAC stream (STREAMINFO, 4096-frame blocks, fixed predictors of order 0..4 with partitioned Rice residuals, constant and verbatim subframes, CRC-8 and CRC-16), which `flac -t`
// and every FLAC reader accept. The decoder reads exactly what this encoder writes (no LPC, one channel, 16 bit): it is the host's own round trip, not a general FLAC player.
// Message / worker thread only (allocates).

#include <cstdint>
#include <vector>

namespace fna::flac
{
    // Appends the FLAC stream of `frames` mono 16-bit samples at `rate` to `out`. False for an empty input or an unsupported rate.
    bool encode(const int16_t* pcm, uint64_t frames, uint32_t rate, std::vector<uint8_t>& out);
    // Reads rate and frame count from the STREAMINFO block without decoding. False when it is not a stream this encoder wrote.
    bool info(const uint8_t* data, size_t size, uint32_t& rate, uint64_t& frames);
    // Decodes a stream written by encode(). False on any malformed byte, a CRC mismatch or an unsupported feature (nothing is guaranteed about `pcm` then).
    bool decode(const uint8_t* data, size_t size, std::vector<int16_t>& pcm, uint32_t& rate);
}
