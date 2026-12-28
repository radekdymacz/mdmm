#pragma once
// Level tracks listening (2026-10-29): the per-track analysis the level law (web/fna-automix.js) needs, measured by the live engine while it plays.
// Each track is read at the same dry tap the live track meters use: after its chain, strip, inserts, fader and pan, at the mix level (normal levels,
// 2026-11-01: a default hit about -12 dBFS), before the DA + ANALOG stage and the output limiter. Per track: the peak, the RMS, how much of the window the
// track was audible, and the energy in the ten octave bands (31.5 Hz .. 16 kHz) of the mono sum, with exactly the formulas the old offline analysis used
// (RBJ band-pass, Q = sqrt(2); a 4096-frame chunk below silentRmsDbfs adds nothing to any band and does not count as playing).
//
// Cost: zero while off (the render does not call in). While listening: a track that is exactly silent in a block costs one scan of 32 samples; an audible
// track runs ten biquads on the mono sum. All state is a fixed array sized for maxTrackCount; start() clears it, nothing allocates, nothing locks.
#include "fnaInternalLevel.h"
#include "fnaTrackMask.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    class TrackListen
    {
    public:
        static constexpr size_t bandCount = 10;
        static constexpr size_t fieldCount = 3 + bandCount + 1;   // per track: peak dBFS, RMS dBFS, playing (0..1), band 0..9 (dB, mean square of the active chunks), complete hits
        static constexpr size_t hitFrames = 1024;   // evidence segment: a hit is a run of segments above silentRmsDbfs that starts after segment 0 and ends before the window does
        // The audible floor: -70 dBFS RMS on the word scale (mean square 1e-7 per channel), at the mix level -57.96 dBFS (x wordToMix squared on the mean square).
        static constexpr double silentRmsDbfs = -70.0 + double(mix::mixLiftDb);
        static constexpr double silentMeanSquare = 1e-7 * double(mix::wordToMix) * double(mix::wordToMix);
        static constexpr size_t chunkFrames = 4096;
        static constexpr std::array<double, bandCount> bandHz{31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
        enum State : uint32_t { Off = 0, Listening = 1, Done = 2 };

        [[nodiscard]] State state() const { return m_state; }
        [[nodiscard]] bool listening() const { return m_state == Listening; }
        [[nodiscard]] static constexpr size_t resultWords() { return maxTrackCount * fieldCount; }

        // Control rate (not the audio callback's business, but it allocates nothing). `rate` is the rate of the tap signal (the project rate), `frames` the window.
        void start(const double rate, const uint64_t frames)
        {
            m_rate = rate > 0 ? rate : 44100.0;
            m_total = std::max<uint64_t>(frames, 1);
            m_done = 0; m_chunk = 0; m_seg = 0; m_segIndex = 0;
            for(size_t b = 0; b < bandCount; ++b)
            {
                const double w = 2.0 * 3.14159265358979323846 * std::min(bandHz[b], m_rate * 0.45) / m_rate;
                const double alpha = std::sin(w) / (2.0 * 1.41421356237309505), a0 = 1.0 + alpha;
                m_c[b] = {alpha / a0, -alpha / a0, -2.0 * std::cos(w) / a0, (1.0 - alpha) / a0};
            }
            m_track = {};
            m_state = Listening;
        }
        void stop() { m_state = Off; }

        // Audio thread, once per track and 32-frame block while listening. left/right are the track's dry tap for this block.
        void block(const size_t track, const float* left, const float* right, const size_t frames)
        {
            if(m_state != Listening || track >= maxTrackCount) return;
            auto& t = m_track[track];
            float pk = t.peak;
            double tt = 0;
            for(size_t f = 0; f < frames; ++f)
            {
                const float a = std::fabs(left[f]), b = std::fabs(right[f]);
                pk = std::max(pk, std::max(a, b));
                tt += double(left[f]) * left[f] + double(right[f]) * right[f];
            }
            t.peak = pk; t.total2 += tt; t.chunk2 += tt; t.seg2 += tt;
            if(tt == 0.0) return;   // exactly silent (an asleep track): the filters keep their state, as the old analysis skipped silent chunks
            for(size_t b = 0; b < bandCount; ++b)
            {
                const auto& c = m_c[b]; auto& s = t.f[b];
                double x1 = s[0], x2 = s[1], y1 = s[2], y2 = s[3], e = 0;
                for(size_t f = 0; f < frames; ++f)
                {
                    const double x = 0.5 * (double(left[f]) + double(right[f])), y = c.b0 * x + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
                    x2 = x1; x1 = x; y2 = y1; y1 = y; e += y * y;
                }
                s = {x1, x2, y1, y2};
                t.pending[b] += 2.0 * e;   // as the energy of both channels (a centred part is the same in each)
            }
        }
        // Audio thread, once per block after every track: advances the window, closes a chunk, finishes the listen.
        void endBlock(const size_t frames, const size_t trackCount)
        {
            if(m_state != Listening) return;
            m_done += frames; m_chunk += frames;
            const bool last = m_done >= m_total;
            m_seg += frames;
            if(m_seg >= hitFrames || last)
            {
                // complete hits (2026-10-29): a hit counts only when it began inside the window (not already sounding in segment 0) and fell quiet again before the window ended,
                // so a peak cut at either edge is never evidence; a track the window caught only in part is "not heard enough" for the level law
                const double floor2 = 2.0 * double(m_seg) * silentMeanSquare;
                for(size_t track = 0; track < trackCount && track < maxTrackCount; ++track)
                {
                    auto& t = m_track[track];
                    const bool on = t.seg2 > floor2;
                    if(on && !t.run) { t.run = true; t.fresh = m_segIndex > 0; }
                    else if(!on && t.run) { if(t.fresh) t.hits += 1.0; t.run = false; }
                    t.seg2 = 0.0;
                }
                m_seg = 0; ++m_segIndex;
            }
            if(m_chunk >= chunkFrames || last)
            {
                const double k = double(m_chunk);
                for(size_t track = 0; track < trackCount && track < maxTrackCount; ++track)
                {
                    auto& t = m_track[track];
                    if(t.chunk2 > 2.0 * k * silentMeanSquare)   // a near-silent chunk adds nothing to any band and does not count as playing
                    {
                        for(size_t b = 0; b < bandCount; ++b) t.energy[b] += t.pending[b];
                        t.active += k;
                    }
                    t.pending.fill(0.0); t.chunk2 = 0.0;
                }
                m_chunk = 0;
            }
            if(last) m_state = Done;
        }
        // Message turn, after Done (or at any time for what was heard so far): the results as dB, maxTrackCount * fieldCount floats.
        const float* results(const size_t trackCount)
        {
            const double total = double(std::max<uint64_t>(m_done, 1));
            for(size_t track = 0; track < maxTrackCount; ++track)
            {
                float* out = &m_out[track * fieldCount];
                const auto& t = m_track[track];
                if(track >= trackCount) { for(size_t i = 0; i < fieldCount; ++i) out[i] = -200.0f; out[2] = 0.0f; out[3 + bandCount] = 0.0f; continue; }
                const double span = std::max(t.active, total * 0.05);
                out[0] = t.peak > 0 ? float(20.0 * std::log10(double(t.peak))) : -200.0f;
                out[1] = t.total2 > 0 ? float(10.0 * std::log10(t.total2 / (2.0 * total))) : -200.0f;
                out[2] = float(t.active / total);
                out[3 + bandCount] = float(t.hits);
                for(size_t b = 0; b < bandCount; ++b) out[3 + b] = t.energy[b] > 0 ? float(10.0 * std::log10(t.energy[b] / (2.0 * span))) : -200.0f;
            }
            return m_out.data();
        }

    private:
        struct Coef { double b0, b2, a1, a2; };
        struct Track
        {
            float peak = 0.0f;
            double total2 = 0.0, chunk2 = 0.0, active = 0.0, seg2 = 0.0, hits = 0.0;
            bool run = false, fresh = false;
            std::array<std::array<double, 4>, bandCount> f{};   // x1 x2 y1 y2 per band
            std::array<double, bandCount> pending{}, energy{};
        };
        State m_state = Off;
        double m_rate = 44100.0;
        uint64_t m_total = 1, m_done = 0, m_chunk = 0, m_seg = 0, m_segIndex = 0;
        std::array<Coef, bandCount> m_c{};
        std::array<Track, maxTrackCount> m_track{};
        std::array<float, maxTrackCount * fieldCount> m_out{};
    };
}
