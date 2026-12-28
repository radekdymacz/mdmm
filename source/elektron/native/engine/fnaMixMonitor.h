#pragma once
// Listen modes of the master: Sub, Highs, Peaks, Side, Mono (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M33). Our port of the audition modes of the Airwindows
// Monitoring3 (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md "Airwindows code (MIT)"). The upstream Monitoring3Proc.cpp is vendored
// for the engine test only (engine/third_party/airwindows/); this file is written for the engine.
// A Listen mode is a way to hear the mix, never part of it: it is the LAST stage of the live output (after the limiter, Output Trim and the meters), it is
// not saved in the project, a bounce / export / stem is rendered by a session that never had it on, and the stems and the tap buses never see it.
// Upstream mode list (Monitoring, Monitoring2 and Monitoring3 hold the same 17): Out24, Out16 (the two dithers), Peaks, Slew, Subs, Mono, Side, Vinyl,
// Aurat, MonoRat, MonoLat, Phone, Cans A, B, C, D, V Trick. There is no noise or "crap" mode upstream; the five modes here are
//   1 Sub    [Subs]   : 26 one-pole low-passes in a row at 2250 / 44100 of the rate each, a decaying make-up gain between them (1.42 falling to 1) and a hard
//                       clip at +-1 after each, so only the lows are left, loud;
//   2 Highs  [Slew]   : the sample-to-sample difference times ln 10, clipped at +-1: what moves fast, the highs;
//   3 Peaks  [Peaks]  : four allpasses (149, 179, 191 and 223 samples at 44.1 kHz, scaled with the rate) with an arcsine curve in front of each and after
//                       the last, scaled to 0 dB at full blast: shows where the signal reaches the rails;
//   4 Side   [Side]   : (L - R) / 2 on the left and its inverse on the right: only what is out of phase;
//   5 Mono   [Mono]   : (L + R) / 2 on both channels (the mono check; replaces the "Noise" mode of the brief, which upstream does not have).
//   6 Mid    (P1)     : our own addition, not upstream: the band between 250 Hz and 4 kHz (two cascaded one-pole low-passes at 4 kHz minus two at 250 Hz), so Low / Mid / High
//                       can each be soloed; no make-up gain.
// The curve modes (Mono-rat, Aurat, Phone, Cans, V Trick, the dithers) are not here.
// Port changes: no dither on the end (upstream always rounds to 24 bit with the Dark dither), no tiny-noise denormal lines (silence stays silence), a
// non-finite sample reads as 0, the Peaks allpass memory is sized for the rate in prepare (never in process), and a mode change fades the old mode out
// and the new one in over about 5 ms each (the filter state is cleared between them) so a change makes no click. Mode 0 is an exact wire.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        enum class ListenMode : uint8_t { Off = 0, Sub = 1, Highs = 2, Peaks = 3, Side = 4, Mono = 5, Mid = 6 };
        inline constexpr uint32_t listenModeCount = 7;

        class Monitor
        {
        public:
            // Allocates the Peaks memory for the rate. The wanted mode survives.
            bool prepare(const double rate)
            {
                if(!(rate > 0.0)) return false;
                m_rate = rate;
                m_scale = rate / 44100.0;
                m_subAmount = (2250.0 / 44100.0) / m_scale;
                double gain = 1.42;
                for(size_t i = 0; i < m_subGain.size(); ++i) { m_subGain[i] = gain; gain = ((gain - 1.0) * 0.75) + 1.0; }
                // upstream: int am = (int)149.0 * overallscale; (truncated)
                m_lens = {std::max(2, int(149.0 * m_scale)), std::max(2, int(179.0 * m_scale)), std::max(2, int(191.0 * m_scale)), std::max(2, int(223.0 * m_scale))};
                for(size_t c = 0; c < 2; ++c)
                    for(size_t s = 0; s < 4; ++s) m_peak[c].buf[s].assign(size_t(m_lens[s]) + 2, 0.0);
                m_midHi = 1.0 - std::exp(-6.283185307179586 * 4000.0 / rate);
                m_midLo = 1.0 - std::exp(-6.283185307179586 * 250.0 / rate);
                m_step = 1.0 / (0.005 * rate);
                clearState();
                m_wet = 0.0;
                m_active = ListenMode::Off;
                return true;
            }

            void setMode(const ListenMode mode) { m_want = mode; }
            [[nodiscard]] ListenMode mode() const { return m_want; }
            // True while the stage changes the sound (a mode is wanted, or one is still fading out).
            [[nodiscard]] bool active() const { return m_want != ListenMode::Off || m_active != ListenMode::Off || m_wet != 0.0; }

            // In place, n frames. Off and settled is an exact wire. No allocation, no lock.
            void process(float* l, float* r, const size_t n)
            {
                if(!active()) return;
                for(size_t i = 0; i < n; ++i)
                {
                    if(m_active != m_want)
                    {   // fade the old mode out, then switch with clean state
                        m_wet -= m_step;
                        if(m_wet <= 0.0) { m_wet = 0.0; m_active = m_want; clearState(); }
                    }
                    else if(m_active != ListenMode::Off && m_wet < 1.0) m_wet = std::min(1.0, m_wet + m_step);
                    if(m_active == ListenMode::Off) continue;
                    const double dl = finite(l[i]), dr = finite(r[i]);
                    double ol = dl, or_ = dr;
                    switch(m_active)
                    {
                    case ListenMode::Sub: sub(ol, or_); break;
                    case ListenMode::Highs: highs(ol, or_); break;
                    case ListenMode::Peaks: peaks(ol, or_); break;
                    case ListenMode::Mid: mid(ol, or_); break;
                    case ListenMode::Side: { const double s = dl - dr; ol = s * 0.5; or_ = -s * 0.5; break; }
                    case ListenMode::Mono: { const double m = dl + dr; ol = or_ = m * 0.5; break; }
                    default: break;
                    }
                    if(m_wet >= 1.0) { l[i] = float(ol); r[i] = float(or_); }
                    else { l[i] = float(dl + (ol - dl) * m_wet); r[i] = float(dr + (or_ - dr) * m_wet); }
                }
            }

        private:
            static double finite(const float v) { return std::isfinite(v) ? double(v) : 0.0; }
            static double clip1(const double v) { return v > 1.0 ? 1.0 : v < -1.0 ? -1.0 : v; }

            void clearState()
            {
                for(auto& c : m_sub) c.fill(0.0);
                m_last = {0.0, 0.0};
                for(auto& c : m_mid) c.fill(0.0);
                for(auto& p : m_peak) { for(auto& b : p.buf) std::fill(b.begin(), b.end(), 0.0); p.pos = {1, 1, 1, 1}; }
            }

            void sub(double& l, double& r)
            {
                const double a = m_subAmount, keep = 1.0 - a;
                l *= m_subGain[0]; r *= m_subGain[0];
                for(size_t s = 0; s < 26; ++s)
                {
                    m_sub[0][s] = m_sub[0][s] * keep + l * a; l = m_sub[0][s];
                    m_sub[1][s] = m_sub[1][s] * keep + r * a; r = m_sub[1][s];
                    if(s < 25) { l *= m_subGain[s + 1]; r *= m_subGain[s + 1]; }
                    l = clip1(l); r = clip1(r);
                }
            }

            void mid(double& l, double& r)
            {
                double* v[2] = {&l, &r};
                for(size_t c = 0; c < 2; ++c)
                {
                    auto& z = m_mid[c];
                    const double x = *v[c];
                    z[0] += (x - z[0]) * m_midHi; z[1] += (z[0] - z[1]) * m_midHi;
                    z[2] += (x - z[2]) * m_midLo; z[3] += (z[2] - z[3]) * m_midLo;
                    *v[c] = z[1] - z[3];
                }
            }

            void highs(double& l, double& r)
            {
                constexpr double ln10 = 2.302585092994045684017991;
                const double sl = (l - m_last[0]) * ln10, sr = (r - m_last[1]) * ln10;
                m_last = {l, r};
                l = clip1(sl); r = clip1(sr);
            }

            // One Midiverb-style allpass of upstream, with its index wrap kept as is.
            static double allpass(std::vector<double>& buf, int& idx, const int m, double x)
            {
                int t = idx - 1; if(t < 0 || t > m) t = m;
                x -= buf[size_t(t)] * 0.5; buf[size_t(idx)] = x; x *= 0.5;
                idx--; if(idx < 0 || idx > m) idx = m;
                return x + buf[size_t(idx)];
            }
            void peaks(double& l, double& r)
            {
                double* v[2] = {&l, &r};
                for(size_t c = 0; c < 2; ++c)
                {
                    auto& p = m_peak[c];
                    double x = std::asin(clip1(*v[c]));
                    for(size_t s = 0; s < 4; ++s)
                    {
                        x = allpass(p.buf[s], p.pos[s], m_lens[s], x);
                        x = std::asin(clip1(x));
                    }
                    *v[c] = x * 0.63679;
                }
            }

            struct PeakChan { std::array<std::vector<double>, 4> buf; std::array<int, 4> pos{1, 1, 1, 1}; };
            double m_rate = 44100.0, m_scale = 1.0, m_subAmount = 0.05, m_step = 0.005, m_wet = 0.0;
            ListenMode m_want = ListenMode::Off, m_active = ListenMode::Off;
            std::array<double, 26> m_subGain{};
            std::array<std::array<double, 26>, 2> m_sub{};
            std::array<double, 2> m_last{};
            double m_midHi = 0.5, m_midLo = 0.05;
            std::array<std::array<double, 4>, 2> m_mid{};
            std::array<int, 4> m_lens{2, 2, 2, 2};
            std::array<PeakChan, 2> m_peak{};
        };
    }
}
