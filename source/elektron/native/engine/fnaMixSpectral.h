#pragma once
// Spectral: a spectral delay (insert kind 67, key "spectral"). Our own code, first principles (Radek's brief 2026-11-05, rework 2026-11-06: "not really crazy
// enough ... spectral granular delay with super short delay and tuned, with stretch and up to 1-2 s delay"). The idea only, no code or numbers of any product.
// It sits on FX returns only (`nodes` in the kind table): it is a wet effect of its own and costs two FFTs per hop, so one shared instance on a return.
//
//   in -> pre-delay (0 .. hop - 1 frames) -> Hann window -> FFT (L + iR packed into one complex FFT)
//      -> per bin: S = X + feedback x R (R = the ring, read Time later; Spread moves each bin's time, Spray adds a random grain of lateness)
//      -> Shift / Stretch / Tune (a phase vocoder moves every partial of S: up or down, warped, or onto the harmonics of a note) -> soft ceiling -> the ring
//      -> out = the ring read at the first-echo time -> inverse FFT -> Hann window -> overlap-add -> out (wet only; the slot's Mix sets the dry).
//
//   * Frame: N = 1024 at up to 50 kHz, 2048 above (the same ~23 ms), hop H = N/4 (75 % overlap). Analysis and synthesis windows are periodic Hann (their product
//     sums to 1.5 at 75 % overlap), so a ring read of whole hops is an exact time delay after overlap-add.
//   * Time 5 .. 2000 ms is the first echo, to the frame: the pre-delay takes the part below a hop, the ring the whole hops, and the N frames of the pipeline are
//     counted in (latency() is 0: the slot's Mix keeps its dry part undelayed, as on any delay). Below N (23 ms) the first echo comes at N; the repeats are Time
//     apart (rounded to the hop, at least one hop: 5.8 ms), so a short Time is a fast loop that rings.
//   * Feedback 0 .. 100 %: the loop gain 0.99 x the knob (x Tone): every pass loses at least 0.09 dB, so at 100 % a repeat almost holds and every tail ends. Two soft
//     ceilings keep a ringing loop bounded: the frame's power (x (1 + q^8)^(-1/16), q = its power over that of -6 dBFS RMS) and each bin (m / (1 + (m / L)^8)^(1/8),
//     L = a 0 dBFS partial); under -6 dBFS they change nothing measurable (the kind stays linear at the mix level: fnaBusInsertTest). A loop
//     shorter than 100 ms loses per pass only its share of what a 100 ms loop loses (gain^(period / 100 ms)), so a short Time rings as long as a 100 ms echo lasts.
//   * Spread -100 .. +100 %: a tilt of time over frequency (log frequency, 50 Hz .. 12.8 kHz). Up: the lows come back early (down to Time / 8), the highs at Time;
//     down: the other way. Each bin repeats at its own time, so every repeat is a chirp and the chirps grow longer pass by pass (dispersion, whooshes).
//   * Spray 0 .. 100 %: every bin and channel reads up to Spray x 500 ms later, a new random lateness every 4 .. 11 hops (a grain per bin): a granular smear,
//     wide in stereo. The frames then add up partly out of phase (up to -3.3 dB); a measured curve gives the output that back.
//   * Shift -12 .. +12 st per pass, Stretch -100 .. +100 % per pass (f' = 220 Hz x (f / 220 Hz)^(1 + 0.12 s)), Tune Off / C .. B (every partial moves onto the
//     nearest harmonic of the note in the octave C3 .. B3, 130.8 .. 246.9 Hz): a phase vocoder moves every partial of S (a peak and its bins up to half way to the
//     next peak) as a block by a whole number of bins and advances its phase at the exact new frequency (identity phase locking), so the pitch is exact. The
//     first echo is moved once, every repeat once more: Shift spirals up or down, Stretch grows more inharmonic, Tune rings at the note (with a short Time a
//     tuned resonator, with a long one echoes that turn into the note).
//   * Tone -100 .. +100 % per pass: down, the highs lose up to 12 dB per pass (darker repeats); up, the lows do (thinner repeats). Never a boost.
//   * Cost: two FFTs of N points per hop for both channels plus per-bin work; the phase vocoder (an atan2 polynomial per bin) runs only while Shift, Stretch or
//     Tune is on. No libm per bin: our own atan2 polynomial (1e-7 rad) and a 4096-point sine table; exp / pow once per control change.
//   * Memory (prepare only): the ring of 2.5 s of frames (2 s of Time + 0.5 s of Spray: 433 hops x 513 bins x 2 channels x complex = 3.6 MB at 44.1 kHz,
//     7.7 MB at 96 kHz) plus about 70 KB of frame state. process() allocates nothing, takes no lock. Fixed-seed xorshift for the Spray: two runs are equal.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertSpectral = 67;

        enum SpectralParam : uint16_t { spTime, spFeedback, spSpread, spSpray, spShift, spStretch, spTune, spTone, spCount };   // eight knobs (MixGraph shadow)

        inline constexpr std::array<ParamSpec, spCount> spectralParams{{
            {spTime,     "sptime",     5,    2000, 379.0f, 0.0f, ParamSpec::Log},
            {spFeedback, "spfeedback", 0,    100,  45.0f,  0.0f, ParamSpec::Lin},
            {spSpread,   "spspread",   -100, 100,  40.0f,  0.0f, ParamSpec::Lin},
            {spSpray,    "spspray",    0,    100,  12.0f,  0.0f, ParamSpec::Lin},
            {spShift,    "spshift",    -12,  12,   0.0f,   0.0f, ParamSpec::Lin},
            {spStretch,  "spstretch",  -100, 100,  0.0f,   0.0f, ParamSpec::Lin},
            {spTune,     "sptune",     0,    12,   0.0f,   0.0f, ParamSpec::Step},   // Off, C, C#, D, D#, E, F, F#, G, G#, A, A#, B
            {spTone,     "sptone",     -100, 100,  -25.0f, 0.0f, ParamSpec::Lin},
        }};

        namespace spectral
        {
            inline constexpr float pi = 3.14159265358979f, twoPi = 6.28318530717959f;

            // An in-place radix-2 complex FFT on split arrays. Twiddles and the bit-reversal table are built in prepare(); run() allocates nothing. The inverse is not
            // scaled (the caller folds 1/N into its synthesis gain).
            class Fft
            {
            public:
                void prepare(const uint32_t n)
                {
                    m_n = n;
                    m_cos.assign(n / 2, 0.0f); m_sin.assign(n / 2, 0.0f); m_rev.assign(n, 0);
                    for(uint32_t k = 0; k < n / 2; ++k) { const double a = 2.0 * 3.14159265358979323846 * double(k) / double(n); m_cos[k] = float(std::cos(a)); m_sin[k] = float(-std::sin(a)); }
                    uint32_t bits = 0; while((1u << bits) < n) ++bits;
                    for(uint32_t i = 0; i < n; ++i) { uint32_t r = 0; for(uint32_t b = 0; b < bits; ++b) if(i & (1u << b)) r |= 1u << (bits - 1 - b); m_rev[i] = r; }
                }
                void run(float* re, float* im, const bool inverse) const
                {
                    const uint32_t n = m_n;
                    for(uint32_t i = 0; i < n; ++i) { const uint32_t j = m_rev[i]; if(j > i) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); } }
                    const float sign = inverse ? -1.0f : 1.0f;
                    for(uint32_t len = 2; len <= n; len <<= 1)
                    {
                        const uint32_t half = len >> 1, step = n / len;
                        for(uint32_t i = 0; i < n; i += len)
                            for(uint32_t k = 0; k < half; ++k)
                            {
                                const float wr = m_cos[k * step], wi = sign * m_sin[k * step];
                                const uint32_t a = i + k, b = a + half;
                                const float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                                re[b] = re[a] - tr; im[b] = im[a] - ti;
                                re[a] += tr; im[a] += ti;
                            }
                    }
                }
                [[nodiscard]] uint32_t size() const { return m_n; }
            private:
                uint32_t m_n = 0;
                std::vector<float> m_cos, m_sin;
                std::vector<uint32_t> m_rev;
            };

            // atan2 by an odd polynomial on [0, 1] (max error about 1e-7 rad) and the octant fix-up: the same numbers on every target, no libm.
            inline float atan2Fast(const float y, const float x)
            {
                const float ax = std::fabs(x), ay = std::fabs(y);
                const float hi = std::max(ax, ay);
                if(hi == 0.0f) return 0.0f;
                const float a = std::min(ax, ay) / hi, s = a * a;
                float r = a * (0.99997726f + s * (-0.33262347f + s * (0.19354346f + s * (-0.11643287f + s * (0.05265332f + s * -0.01172120f)))));
                if(ay > ax) r = 1.57079632679f - r;
                if(x < 0.0f) r = pi - r;
                return y < 0.0f ? -r : r;
            }

            // Wraps a phase into [-pi, pi).
            inline float wrap(const float p) { return p - twoPi * std::floor(p * (1.0f / twoPi) + 0.5f); }

            // sin and cos from one 4096-point table with linear interpolation (built once in prepare).
            class SinCos
            {
            public:
                static constexpr uint32_t size = 4096;
                void prepare() { m_t.resize(size + 1); for(uint32_t i = 0; i <= size; ++i) m_t[i] = float(std::sin(2.0 * 3.14159265358979323846 * double(i) / double(size))); }
                void get(float angle, float& c, float& s) const
                {
                    float x = angle * (float(size) / twoPi);
                    x -= float(size) * std::floor(x * (1.0f / float(size)));   // [0, size)
                    const auto at = [this](float v) { const uint32_t i = std::min(uint32_t(v), size - 1); const float f = v - float(i); return m_t[i] + (m_t[i + 1] - m_t[i]) * f; };
                    s = at(x);
                    float xc = x + float(size / 4); if(xc >= float(size)) xc -= float(size);
                    c = at(xc);
                }
            private:
                std::vector<float> m_t;
            };

            inline uint32_t xorshift(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
            inline float u01(uint32_t& s) { return float(xorshift(s) >> 8) * (1.0f / 16777216.0f); }
        }

        class SpectralProcessor final : public MixProcessor
        {
        public:
            static constexpr double maxTimeSeconds = 2.0, maxSpraySeconds = 0.5;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_n = rate > 50000.0 ? 2048u : 1024u;
                m_h = m_n / 4;
                m_b = m_n / 2 + 1;
                m_fft.prepare(m_n);
                m_sc.prepare();
                m_win.resize(m_n);
                for(uint32_t i = 0; i < m_n; ++i) m_win[i] = float(0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * double(i) / double(m_n)));
                m_norm = 1.0f / (float(m_n) * 1.5f);
                m_ceiling = float(m_n) * 0.25f;   // the peak bin of a 0 dBFS partial under the Hann window
                m_frameCeiling = double(m_n) * double(m_n) * 0.375 * 0.25 / 2.0;   // the power of half a frame of -6 dBFS RMS (Parseval, Hann)
                m_re.assign(m_n, 0.0f); m_im.assign(m_n, 0.0f);
                m_maxP = uint32_t(std::lround(maxTimeSeconds * rate / double(m_h)));
                m_maxSpray = uint32_t(std::lround(maxSpraySeconds * rate / double(m_h)));
                m_frames = m_maxP + m_maxSpray + 2;
                for(int c = 0; c < 2; ++c)
                {
                    m_in[c].assign(m_n, 0.0f); m_acc[c].assign(m_n, 0.0f); m_out[c].assign(m_h, 0.0f); m_pre[c].assign(m_h, 0.0f);
                    for(auto* v : {&m_sr[c], &m_si[c], &m_yr[c], &m_yi[c], &m_prevPh[c], &m_syn[c]}) v->assign(m_b, 0.0f);
                    m_spray[c].assign(m_b, 0); m_sprayLeft[c].assign(m_b, 1);
                    m_ringRe[c].assign(size_t(m_frames) * m_b, 0.0f); m_ringIm[c].assign(size_t(m_frames) * m_b, 0.0f);
                }
                for(auto* v : {&m_mag, &m_ph, &m_freq, &m_dmag, &m_drel, &m_rFreq, &m_rPsi, &m_pos, &m_fbk}) v->assign(m_b, 0.0f);
                m_dpk.assign(m_b, -1); m_rDest.assign(m_b, 0); m_rSrc.assign(m_b, 0); m_peaks.assign(m_b, 0);
                m_pk.assign(m_b, 1); m_ok.assign(m_b, 0); m_warp.assign(m_b + 1, 0.0f);
                for(uint32_t k = 0; k < m_b; ++k)
                {
                    const double hz = double(k) * rate / double(m_n);
                    m_pos[k] = float(std::clamp(std::log2(std::max(hz, 50.0) / 50.0) / 8.0, 0.0, 1.0));   // 50 Hz .. 12.8 kHz on a log scale
                }
                m_dirty = true; m_lastStretch = 1e9f;
                reset();
                return true;
            }
            void reset() override
            {
                for(int c = 0; c < 2; ++c)
                {
                    for(auto* v : {&m_in[c], &m_acc[c], &m_out[c], &m_pre[c], &m_prevPh[c], &m_syn[c]}) std::fill(v->begin(), v->end(), 0.0f);
                    std::fill(m_ringRe[c].begin(), m_ringRe[c].end(), 0.0f); std::fill(m_ringIm[c].begin(), m_ringIm[c].end(), 0.0f);
                    std::fill(m_spray[c].begin(), m_spray[c].end(), 0u); std::fill(m_sprayLeft[c].begin(), m_sprayLeft[c].end(), uint16_t(1));
                }
                m_pos0 = m_n - m_h; m_preW = 0; m_slot = 0; m_moved = false; m_quiet = 1u << 30; m_rng = 0x5EC7A1u;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                    case spTime:     m_timeMs = std::clamp(value, 5.0f, 2000.0f); break;
                    case spFeedback: m_feedback = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case spSpread:   m_spread = std::clamp(value, -100.0f, 100.0f) * 0.01f; break;
                    case spSpray:    m_sprayAmt = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case spShift:    m_shift = std::clamp(value, -12.0f, 12.0f); break;
                    case spStretch:  m_stretch = std::clamp(value, -100.0f, 100.0f) * 0.01f; break;
                    case spTune:     m_tune = std::clamp(int(std::lround(value)), 0, 12); break;
                    case spTone:     m_tone = std::clamp(value, -100.0f, 100.0f) * 0.01f; break;
                    default: return;
                }
                m_dirty = true;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const uint32_t full = m_n, hop = m_h;
                for(uint32_t f = 0; f < n; ++f)
                {
                    // the pre-delay (the part of Time below a hop): a ring of one hop, read m_preDelay frames behind the write
                    m_pre[0][m_preW] = l[f]; m_pre[1][m_preW] = r[f];
                    const uint32_t rd = (m_preW + hop - m_preDelay) % hop;
                    m_in[0][m_pos0] = m_pre[0][rd]; m_in[1][m_pos0] = m_pre[1][rd];
                    if(++m_preW == hop) m_preW = 0;
                    const uint32_t o = m_pos0 - (full - hop);
                    l[f] = m_out[0][o]; r[f] = m_out[1][o];
                    if(++m_pos0 == full) { frame(); m_pos0 = full - hop; }
                }
            }
            // Awake while the pipeline or the ring can still hand back sound: hops since the last frame in, out or written to the ring above the rest floor, against
            // the longest read (bounded: a feedback loop that falls under the floor stops writing sound).
            [[nodiscard]] bool tailActive() const override { return uint64_t(m_quiet) < uint64_t(m_frames) + 8u; }
            [[nodiscard]] bool pending() const override { return tailActive(); }
            [[nodiscard]] bool stereo() const override { return m_sprayAmt > 0.0f; }   // the Spray differs per channel
            [[nodiscard]] uint32_t frameSize() const { return m_n; }
            [[nodiscard]] uint32_t hopSize() const { return m_h; }

        private:
            void frame()
            {
                const uint32_t N = m_n, B = m_b, H = m_h, half = N / 2, F = m_frames;
                float inPeak = 0.0f;
                for(uint32_t i = 0; i < N; ++i)
                {
                    m_re[i] = m_in[0][i] * m_win[i]; m_im[i] = m_in[1][i] * m_win[i];
                    inPeak = std::max(inPeak, std::max(std::fabs(m_in[0][i]), std::fabs(m_in[1][i])));
                }
                m_fft.run(m_re.data(), m_im.data(), false);
                for(uint32_t k = 0; k <= half; ++k)
                {
                    const uint32_t kk = (N - k) & (N - 1);
                    m_sr[0][k] = 0.5f * (m_re[k] + m_re[kk]); m_si[0][k] = 0.5f * (m_im[k] - m_im[kk]);
                    m_sr[1][k] = 0.5f * (m_im[k] + m_im[kk]); m_si[1][k] = -0.5f * (m_re[k] - m_re[kk]);
                }
                if(m_dirty) controls();
                const bool moved = m_ratio != 1.0f || m_stretch != 0.0f || m_tune > 0;
                const bool start = moved && !m_moved;
                m_moved = moved;
                float writePeak = 0.0f;
                const float L = m_ceiling, L2 = L * L, knee = 0.4f * L;
                for(int c = 0; c < 2; ++c)
                {
                    float* sr = m_sr[c].data(); float* si = m_si[c].data();
                    float* ringRe = m_ringRe[c].data(); float* ringIm = m_ringIm[c].data();
                    uint32_t* spray = m_spray[c].data(); uint16_t* left = m_sprayLeft[c].data();
                    // Spray: a new random lateness per bin every 4 .. 11 hops
                    if(m_sprayHops > 0)
                        for(uint32_t k = 0; k < B; ++k)
                        {
                            if(--left[k] != 0) continue;
                            spray[k] = uint32_t(spectral::u01(m_rng) * float(m_sprayHops + 1)); if(spray[k] > m_sprayHops) spray[k] = m_sprayHops;
                            left[k] = uint16_t(4 + (spectral::xorshift(m_rng) >> 29));
                        }
                    else std::fill(spray, spray + B, 0u);
                    // S = X + feedback x the ring read one period back (per bin)
                    for(uint32_t k = 0; k < B; ++k)
                    {
                        const float g = m_fbk[k];
                        if(g == 0.0f) continue;
                        const uint32_t d = m_pk[k] + spray[k];
                        const size_t ri = size_t((m_slot + F - d) % F) * B + k;
                        sr[k] += g * ringRe[ri]; si[k] += g * ringIm[ri];
                    }
                    if(moved) move(c, start);
                    // the soft ceilings (the frame's power, then each bin), then the ring
                    float frameGain = 1.0f;
                    {
                        double e = 0.0;
                        for(uint32_t k = 0; k < B; ++k) e += double(sr[k]) * sr[k] + double(si[k]) * si[k];
                        const double q = e / m_frameCeiling;
                        if(q > 0.25) { const double q2 = q * q, q4 = q2 * q2; frameGain = float(std::pow(1.0 + q4 * q4, -0.0625)); }
                    }
                    const size_t w = size_t(m_slot) * B;
                    for(uint32_t k = 0; k < B; ++k)
                    {
                        float yr = sr[k] * frameGain, yi = si[k] * frameGain;
                        const float m2 = yr * yr + yi * yi;
                        if(m2 > knee * knee)
                        {
                            const float q = m2 / L2, q2 = q * q;
                            const float g = 1.0f / std::sqrt(std::sqrt(std::sqrt(1.0f + q2 * q2)));
                            yr *= g; yi *= g;
                        }
                        if(std::fabs(yr) < 1e-20f) yr = 0.0f;
                        if(std::fabs(yi) < 1e-20f) yi = 0.0f;
                        if(k == 0 || k == B - 1) yi = 0.0f;
                        writePeak = std::max(writePeak, std::max(std::fabs(yr), std::fabs(yi)));
                        ringRe[w + k] = yr; ringIm[w + k] = yi;
                    }
                    // the output: the ring at the first-echo time of each bin
                    float* yr = m_yr[c].data(); float* yi = m_yi[c].data();
                    for(uint32_t k = 0; k < B; ++k)
                    {
                        const uint32_t d = m_ok[k] + spray[k];
                        const size_t ri = size_t((m_slot + F - d) % F) * B + k;
                        yr[k] = ringRe[ri]; yi[k] = ringIm[ri];
                    }
                }
                m_slot = (m_slot + 1) % F;
                // merge L + iR and back to time
                const float* lr = m_yr[0].data(); const float* li = m_yi[0].data(); const float* rr = m_yr[1].data(); const float* ri = m_yi[1].data();
                m_re[0] = lr[0]; m_im[0] = rr[0];
                m_re[half] = lr[half]; m_im[half] = rr[half];
                for(uint32_t k = 1; k < half; ++k)
                {
                    m_re[k] = lr[k] - ri[k]; m_im[k] = li[k] + rr[k];
                    m_re[N - k] = lr[k] + ri[k]; m_im[N - k] = rr[k] - li[k];
                }
                m_fft.run(m_re.data(), m_im.data(), true);
                float outPeak = 0.0f;
                for(uint32_t i = 0; i < N; ++i)
                {
                    const float wv = m_win[i] * m_norm * m_outGain;
                    m_acc[0][i] += m_re[i] * wv; m_acc[1][i] += m_im[i] * wv;
                }
                for(int c = 0; c < 2; ++c)
                {
                    for(uint32_t i = 0; i < H; ++i) { m_out[c][i] = m_acc[c][i]; outPeak = std::max(outPeak, std::fabs(m_acc[c][i])); }
                    std::copy(m_acc[c].begin() + H, m_acc[c].end(), m_acc[c].begin());
                    std::fill(m_acc[c].end() - H, m_acc[c].end(), 0.0f);
                    std::copy(m_in[c].begin() + H, m_in[c].end(), m_in[c].begin());
                }
                // a written bin above the floor of a partial (restFloorMix x N / 4, with room) keeps the ring awake
                if(inPeak > restFloorMix || outPeak > restFloorMix || writePeak > restFloorMix * float(N) * 0.125f) m_quiet = 0; else if(m_quiet < (1u << 30)) ++m_quiet;
            }

            // Per control change (exp / pow here, never per bin per frame).
            void controls()
            {
                m_dirty = false;
                const uint32_t B = m_b, N = m_n, H = m_h;
                const double sr = m_rate;
                const uint32_t P = std::clamp(uint32_t(std::lround(double(m_timeMs) * 0.001 * sr / double(H))), 1u, m_maxP);
                const uint32_t A = std::max(uint32_t(std::lround(double(m_timeMs) * 0.001 * sr)), N);   // the first echo, in frames
                const uint32_t dOut = (A - N) / H;
                m_preDelay = (A - N) - dOut * H;
                const float s = m_spread, t = m_tone;
                const double g = 0.99 * double(m_feedback), refHops = 0.1 * sr / double(H);   // the gain per pass of a 100 ms (or longer) loop
                for(uint32_t k = 0; k < B; ++k)
                {
                    const double pos = m_pos[k];
                    const double f = s > 0.0f ? std::pow(8.0, -double(s) * (1.0 - pos)) : s < 0.0f ? std::pow(8.0, double(s) * pos) : 1.0;
                    const uint32_t pk = std::clamp(uint32_t(std::lround(double(P) * f)), 1u, P);
                    m_pk[k] = pk;
                    m_ok[k] = dOut > P - pk ? dOut - (P - pk) : 0u;
                    // a loop shorter than 100 ms loses per pass only its share of the 100 ms loss: a short Time rings as long as a 100 ms echo lasts
                    const double toneDb = t < 0.0f ? 12.0 * double(t) * pos : -12.0 * double(t) * (1.0 - pos);
                    const double share = std::min(1.0, double(pk) / refHops);
                    m_fbk[k] = g > 0.0 ? float(std::pow(g * std::pow(10.0, toneDb / 20.0), share)) : 0.0f;
                }
                m_sprayHops = std::min(m_maxSpray, uint32_t(std::lround(double(m_sprayAmt) * maxSpraySeconds * sr / double(H))));
                // Spray makes neighbouring bins read different frames, so the overlapping frames add up partly out of phase and the output loses power (measured on
                // noise: 1.6 dB at 2 %, 2.4 dB at 10 %, 3.3 dB from 50 %); the output gets it back (the loop does not lose it: it stays in frames)
                m_outGain = m_sprayHops > 0 ? float(std::pow(10.0, (1.4 + 1.95 * (1.0 - std::exp(-double(m_sprayAmt) * 100.0 / 14.0))) / 20.0)) : 1.0f;
                m_ratio = m_shift == 0.0f ? 1.0f : float(std::exp2(double(m_shift) / 12.0));
                if(m_stretch != m_lastStretch)
                {
                    m_lastStretch = m_stretch;
                    const double ref = 220.0 * double(N) / sr, e = 1.0 + 0.12 * double(m_stretch);
                    for(uint32_t k = 0; k <= B; ++k) m_warp[k] = k == 0 ? 0.0f : float(ref * std::pow(double(k) / ref, e));
                }
                m_f0 = m_tune > 0 ? float(220.0 * std::exp2(double(m_tune - 10) / 12.0) * double(N) / sr) : 0.0f;   // in bins: C3 (1) .. B3 (12), A3 = 220 Hz
            }

            // The phase vocoder on S of channel c: every partial (a peak and its bins up to half way to the next) moves as a block to its new frequency (Shift, then
            // Stretch, then the nearest harmonic of Tune); its phase advances at that frequency and its bins keep their offsets to it. Where two blocks land on one
            // bin the louder keeps it. S is replaced by the moved frame.
            void move(const int c, const bool start)
            {
                const uint32_t B = m_b, N = m_n, H = m_h;
                float* sr = m_sr[c].data(); float* si = m_si[c].data();
                float* prev = m_prevPh[c].data(); float* syn = m_syn[c].data();
                const float adv = spectral::twoPi * float(H) / float(N), toBins = float(N) / (spectral::twoPi * float(H));
                float* mag = m_mag.data(); float* ph = m_ph.data(); float* fr = m_freq.data();
                for(uint32_t k = 0; k < B; ++k)
                {
                    const float m = std::sqrt(sr[k] * sr[k] + si[k] * si[k]);
                    const float p = spectral::atan2Fast(si[k], sr[k]);
                    fr[k] = float(k) + spectral::wrap(p - prev[k] - adv * float(k)) * toBins;
                    prev[k] = p; mag[k] = m; ph[k] = p;
                }
                float* dmag = m_dmag.data(); int* dpk = m_dpk.data(); float* drel = m_drel.data();
                std::fill(dmag, dmag + B, 0.0f); std::fill(dpk, dpk + B, -1);
                uint32_t np = 0;
                for(uint32_t k = 1; k + 1 < B; ++k) if(mag[k] > 1e-12f && mag[k] > mag[k - 1] && mag[k] >= mag[k + 1]) m_peaks[np++] = k;
                uint32_t regions = 0;
                const float top = float(B - 1);
                for(uint32_t i = 0; i < np; ++i)
                {
                    const uint32_t pk = m_peaks[i];
                    const uint32_t lo = i == 0 ? 1u : (m_peaks[i - 1] + pk) / 2 + 1, hi = i + 1 == np ? B - 1 : (pk + m_peaks[i + 1]) / 2 + 1;
                    float f = fr[pk] * m_ratio;
                    if(!(f > 0.0f) || f >= top) continue;
                    if(m_stretch != 0.0f) { const uint32_t j = uint32_t(f); f = m_warp[j] + (m_warp[j + 1] - m_warp[j]) * (f - float(j)); }
                    if(m_f0 > 0.0f) f = m_f0 * std::max(1.0f, std::floor(f / m_f0 + 0.5f));
                    if(!(f > 0.0f) || f >= top) continue;
                    const int off = int(std::floor(f - fr[pk] + 0.5f));
                    const uint32_t r = regions++;
                    m_rSrc[r] = pk; m_rFreq[r] = f; m_rDest[r] = uint32_t(std::clamp(int(pk) + off, 1, int(B) - 2));
                    for(uint32_t k = lo; k < hi; ++k)
                    {
                        const int d = int(k) + off;
                        if(d < 1 || d >= int(B) - 1 || mag[k] <= dmag[d]) continue;
                        dmag[d] = mag[k]; dpk[d] = int(r); drel[d] = ph[k] - ph[pk];
                    }
                }
                // each block's phase: its landing bin advances at the new frequency from where that bin was last frame (or the analysis phase on the first frame)
                for(uint32_t r = 0; r < regions; ++r) m_rPsi[r] = start ? ph[m_rSrc[r]] : spectral::wrap(syn[m_rDest[r]] + m_rFreq[r] * adv);
                for(uint32_t k = 0; k < B; ++k)
                {
                    syn[k] = dpk[k] >= 0 ? spectral::wrap(m_rPsi[uint32_t(dpk[k])] + drel[k]) : spectral::wrap(syn[k] + float(k) * adv);
                    if(dmag[k] > 0.0f) { float cs, sn; m_sc.get(syn[k], cs, sn); sr[k] = dmag[k] * cs; si[k] = dmag[k] * sn; }
                    else { sr[k] = 0.0f; si[k] = 0.0f; }
                }
            }

            double m_rate = 44100.0;
            uint32_t m_n = 1024, m_h = 256, m_b = 513, m_pos0 = 768, m_frames = 2, m_slot = 0, m_quiet = 0, m_rng = 1, m_preW = 0, m_preDelay = 0;
            uint32_t m_maxP = 1, m_maxSpray = 0, m_sprayHops = 0;
            float m_norm = 1.0f, m_ceiling = 256.0f, m_outGain = 1.0f;
            double m_frameCeiling = 1.0;
            float m_timeMs = 379.0f, m_feedback = 0.45f, m_spread = 0.4f, m_sprayAmt = 0.12f, m_shift = 0.0f, m_stretch = 0.0f, m_tone = -0.25f;
            int m_tune = 0;
            float m_ratio = 1.0f, m_f0 = 0.0f, m_lastStretch = 1e9f;
            bool m_moved = false, m_dirty = true;
            spectral::Fft m_fft;
            spectral::SinCos m_sc;
            std::vector<float> m_win, m_re, m_im, m_warp, m_pos, m_fbk, m_mag, m_ph, m_freq, m_dmag, m_drel, m_rFreq, m_rPsi;
            std::vector<uint32_t> m_pk, m_ok, m_peaks, m_rDest, m_rSrc;
            std::vector<int> m_dpk;
            std::vector<uint32_t> m_spray[2];
            std::vector<uint16_t> m_sprayLeft[2];
            std::vector<float> m_in[2], m_acc[2], m_out[2], m_pre[2], m_sr[2], m_si[2], m_yr[2], m_yi[2], m_prevPh[2], m_syn[2], m_ringRe[2], m_ringIm[2];
        };
    }
}
