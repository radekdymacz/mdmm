#pragma once
// Twenty-four drums of our own for DPRO-BBOX, for a build without the original recordings (fnaOriginalSamples.h). Each is calculated from one row below:
// a tone whose pitch falls, a second partial, and noise through a band-pass, each with its own decay. The kinds, lengths, pitches and levels follow
// what the machine's names promise (BD1, SD1, TOM1 ...) and what was measured at its output; no recorded data is in here.
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna::mm::dproDrums
{
    constexpr double rate = 45500.0;    // codes a second at PTCH 64
    struct Drum
    {
        double ms;                                  // length; the last eighth fades out
        double from, to, glide;                     // tone: start and end in Hz, time constant of the fall in ms
        double tone, toneDecay;                     // level, time constant in ms
        double ratio, partial;                      // second partial: its frequency over the tone's, its level
        double noise, noiseDecay, centre, q;        // noise: level, time constant in ms, band in Hz and its sharpness
        double level = 1.0;                         // the whole drum's peak
    };
    inline constexpr std::array<Drum, 24> drums = {{
        { 62,  170,   34, 12,  1.3,  24, 1.00,  0.0, 0.10,   3, 2500, 0.7},       // BD1
        { 56,  200,  170, 20,  1.2,  40, 1.00,  0.0,  1.5,  18, 1400, 0.5},       // SD1
        {200,  195,  145, 90,  0.7, 250, 1.52,  0.1, 0.05,   8, 1500, 0.7},       // TOM1
        {180,  195,  120, 80,  0.6, 110, 1.50,  0.1,  1.3,  60, 3500, 0.5},       // TOM2
        {130,  256,  240, 40,  0.8, 110, 1.50,  0.1, 0.05,   6, 2000, 0.7},       // BONG
        { 82,  100,  100, 10,  0.0,  10, 1.00,  0.0, 2.20,  60, 1350, 2.0},       // CLAP
        { 38,  300,  190, 10,  1.0,  12, 1.70,  0.5, 0.50,   8, 2000, 0.8},       // RIM
        { 60,  437,  437, 10,  1.1,  40, 1.48,  0.7, 0.00,   5, 2000, 0.7},       // COW
        { 42, 5150, 5150, 10,  0.2,  20, 1.31,  0.6, 0.45,  22, 6500, 0.6,  0.8}, // CH
        {212, 5280, 5280, 10,  0.1, 200, 1.31,  0.6, 0.45, 170, 5200, 0.6,  0.6}, // OH
        {212, 8690, 8690, 10,  0.1, 140, 1.17,  0.6, 0.45, 120, 9000, 0.9,  0.6}, // RIDE
        {350, 4530, 4530, 10,  0.1, 200, 1.37,  0.6,  0.9, 210, 5200, 0.5},       // CRSH
        { 74,  200,   58, 18,  1.3,  90, 1.00,  0.0, 0.05,   3, 2500, 0.7},       // BD2
        { 80,  240,  212, 20,  0.8,  20, 1.00,  0.0,  1.5,  24, 3200, 0.5},       // SD2
        {175,  383,  370, 30,  0.6,  75, 2.71,  0.3,  1.2,  50, 2500, 0.5},       // TIMB
        { 82,  875,  870, 10,  0.5,  25, 1.50,  0.5,  1.0,  14, 7500, 0.5,  0.8}, // AGGO
        {262,  156,  148, 60,  1.0, 180, 2.70, 0.35, 0.08,  60,  900, 0.7},       // TIMP
        { 36, 2600, 2600, 10, 0.35,   9, 1.00,  0.0, 0.60,   9, 2900, 1.5,  0.5}, // SNAP
        { 28, 2600, 2595, 10,  1.0,  10, 1.00,  0.0, 0.00,   5, 2600, 0.7},       // WOOD
        { 72, 5680, 5680, 10,  0.4,  40, 1.47,  1.2, 0.40,  14, 9500, 0.6, 0.75}, // TRI
        { 82, 9000, 9000, 10,  0.0,  10, 1.00,  0.0, 0.90,  38, 9300, 1.2, 0.75}, // SHKR
        { 82, 7300, 7300, 10,  0.0,  10, 1.00,  0.0, 0.90,  70, 8200, 0.9,  0.8}, // MARA
        { 62, 2935, 2945, 30,  0.7,  90, 1.00,  0.0, 0.02,  40, 3000, 0.7},       // WHSL
        { 24,  452,  450, 10,  1.1,  30, 1.00,  0.0, 0.00,   5, 2000, 0.7},       // BLIP
    }};

    // The drum's 12-bit codes, two to a word, at most `_words` words.
    inline std::vector<int32_t> words(const size_t _drum, const size_t _words)
    {
        constexpr double twoPi = 6.283185307179586476925286766559;
        const auto& d = drums[_drum];
        const size_t count = std::min(size_t(d.ms * 0.001 * rate) & ~size_t(1), 2 * _words);
        const auto fall = [](const double _ms) { return std::exp(-1000.0 / (_ms * rate)); };
        const double glide = fall(d.glide), toneFall = fall(d.toneDecay), noiseFall = fall(d.noiseDecay);
        const double g = std::tan(0.5 * twoPi * d.centre / rate), damp = 1.0 / d.q, scale = 1.0 / (1.0 + g * (g + damp));
        double bend = d.from - d.to, tone = d.tone, noise = d.noise, phase = 0.0, low = 0.0, held = 0.0, peak = 1e-9;
        uint32_t seed = 0x1f2e3d4cu + uint32_t(_drum) * 0x9e3779b9u;
        std::vector<double> v(count);
        for(size_t i = 0; i < count; ++i)
        {
            phase += twoPi * (d.to + bend) / rate;
            bend *= glide;
            seed = seed * 1664525u + 1013904223u;
            const double band = scale * (held + g * (double(seed >> 20) / 2048.0 - 1.0 - low));
            const double passed = low + g * band;
            held = 2.0 * band - held;
            low = 2.0 * passed - low;
            const double tail = std::min(1.0, 8.0 * double(count - i) / double(count));
            v[i] = tail * std::tanh(tone * (std::sin(phase) + d.partial * std::sin(phase * d.ratio)) + noise * band);
            tone *= toneFall;
            noise *= noiseFall;
            peak = std::max(peak, std::fabs(v[i]));
        }
        std::vector<int32_t> out(count / 2);
        const auto code = [&](const size_t _i) { return uint32_t(std::lround(v[_i] / peak * d.level * 2000.0)) & 0xfff; };
        for(size_t w = 0; w < out.size(); ++w) out[w] = int32_t((code(2 * w) << 12 | code(2 * w + 1)) << 8) >> 8;
        return out;
    }
}
