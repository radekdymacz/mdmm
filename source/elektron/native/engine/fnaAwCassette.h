#pragma once
// Our port of the Airwindows IronOxide5 as the Cassette insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M40). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What it does (read from the source): a tape machine with the head bump, the top roll-off, wow and flutter, and tape noise, in this order.
//  1. Flutter: the input is written into a short delay (31 samples) and read back at a moving offset, 0 to 2 * depth samples (depth = Flutter^2 *
//     rate / 44100) with linear interpolation. A sine sweep moves the offset; each time a sweep wraps, a new random speed 0.02..1 is drawn.
//  2. A one-pole high-pass (amount = Tape Low ips / 430 / rate scale) leans out the lows, then Input gain and a sin() soft clip (clamped at pi/2).
//  3. The tape shaping: fast = fast / fastTaper + sample, the output is fast / fastTaper / (5 / ips), clipped by sin() again. This is a leaky integrator,
//     a one-pole low-pass whose corner is set by Tape High (ips, 1.5..150): fastTaper = 1 + ips / 15 / scale (the top roll-off). Two sets of this state
//     are used turn by turn (upstream's flip), each runs at half rate. Upstream also has a "slow" path (a 33-tap comb over the last 131 samples
//     for the head bump, run by Tape Low) but its history counter `gcount` is never advanced in the upstream source (checked on commit e68f75154ed0
//     and on master, 2026-10-24), so the comb reads only zeros and the path adds nothing; the port keeps upstream's sound and leaves the path out. Tape
//     Low therefore sets only the high-pass of step 2. (If the head bump is wanted later, advance the counter: a separate decision.)
//  4. Noise: a "slew based" noise: the signal is cross-faded towards the previous dry sample by randy = (0.55 + t + rand t) * Noise / 2,
//     t = 0.04 + 0.11 / sqrt(ips). It dulls fast changes by a random amount, so it adds hiss-like grit only where the signal moves.
//  5. Output gain. Upstream's Inv/Dry/Wet is kept at wet (1.0): the slot Mix does the blend.
// Knobs, plain names (upstream names in brackets), in slot order: Input [Input Trim] -18..18 dB, Output [Output Trim] -18..18 dB, Tape High
// [Tape High] 1.5..150 ips, Tape Low [Tape Low] 1.5..150 ips, Flutter [Flutter] 0..100 %, Noise [Noise] 0..100 %. Defaults are upstream's
// (16.35 ips both, Flutter 50 %, Noise 50 %, 0 dB).
// Port changes: no dither and no tiny-noise line; the random generator is upstream's xorshift32 with fixed seeds (so two renders are bit-identical;
// it steps once per sample for each channel as upstream's dither does); a non-finite sample reads as 0 and a huge one is held at +-1000; Input,
// Output and Noise glide linearly over each block, the filter settings (ips, flutter depth) change at once as upstream's do; sin() is a polynomial
// (error under 1e-12), so the callback calls no libm per sample. The rate scale is held to 0.25..8. No latency. The fast path can ring for a while
// at Tape High 1.5 ips: tailActive() is true until all memory is below -140 dB.
#include "fnaAwMath.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertCassette = 36;

        // Input is slot 0 like Tube and Filter, Output slot 1 like Drum Punch, Focus and Filter (the host maps a knob name to one index for all kinds).
        enum CassetteParam : uint16_t { cassetteInput = 0, cassetteOutput = 1, cassetteHigh = 2, cassetteLow = 3, cassetteFlutter = 4, cassetteNoise = 5 };

        inline constexpr std::array<ParamSpec, 6> cassetteParams{{
            {cassetteInput, "input", -18, 18, 0, 0.0f, ParamSpec::Lin},
            {cassetteOutput, "output", -18, 18, -2.5f, 0.0f, ParamSpec::Lin},
            {cassetteHigh, "tapehigh", 1.5f, 150, 16.35f, 0.0f, ParamSpec::Lin},
            {cassetteLow, "tapelow", 1.5f, 150, 16.35f, 0.0f, ParamSpec::Lin},
            {cassetteFlutter, "flutter", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {cassetteNoise, "noise", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        class CassetteProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_scale = std::clamp((rate > 0 ? rate : 44100.0) / 44100.0, 0.25, 8.0);
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_in = m_inTarget; m_out = m_outTarget; m_noise = m_noiseTarget;
                for(auto& c : m_ch) c = Chan{};
                m_ch[0].seed = 0x1badc0deu; m_ch[1].seed = 0x2f6e2b11u;
                m_flip = false; m_fcount = 0;
                m_sweep = 0.0; m_rateof = 0.5; m_nextmax = 0.5;
                m_tail = false;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= cassetteParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, cassetteParams[id].min, cassetteParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const double dIn = (m_inTarget - m_in) * inv, dOut = (m_outTarget - m_out) * inv, dNoise = (m_noiseTarget - m_noise) * inv;
                // Constants of the block (upstream computes them once per block).
                const double ips = m_ips, lps = m_lps;
                const double tempRandy = 0.04 + 0.11 / std::sqrt(ips);
                const double iirAmount = lps / 430.0 / m_scale;
                const double lowspeedscale = (5.0 / ips) * m_scale;
                const double fastTaper = 1.0 + (ips / 15.0) / m_scale;
                const double depth = m_flutter * m_flutter * m_scale;
                const double fluttertrim = 0.00581 / m_scale;
                const double sweeptrim = (0.0005 * depth) / m_scale;
                const double newrate = 0.006 / m_scale, oldrate = 1.0 - newrate;
                constexpr double tupi = 6.283185307179586;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double f = double(i + 1);
                    const double inputgain = m_in + dIn * f, outputgain = m_out + dOut * f, noise = m_noise + dNoise * f;
                    double x[2] = {awmath::sanitise(l[i]), awmath::sanitise(r[i])};
                    const double dry[2] = {x[0], x[1]};
                    // 1. flutter: write into the short delay, read at the moving offset
                    const double flutterrandy = awmath::unit(m_ch[0].seed);
                    if(m_fcount < 0 || m_fcount > 30) m_fcount = 30;
                    int flutcount = m_fcount;
                    for(int c = 0; c < 2; ++c) m_ch[c].fl[flutcount + 31] = m_ch[c].fl[flutcount] = x[c];
                    const double offset = (1.0 + awmath::sine(m_sweep)) * depth;
                    const double floorOff = std::floor(offset), flooroffset = offset - floorOff;
                    flutcount += int(floorOff);
                    for(int c = 0; c < 2; ++c) x[c] = m_ch[c].fl[flutcount] * (1.0 - flooroffset) + m_ch[c].fl[flutcount + 1] * flooroffset;
                    m_rateof = (m_nextmax * newrate) + (m_rateof * oldrate);
                    m_sweep += m_rateof * fluttertrim;
                    m_sweep += m_sweep * sweeptrim;
                    if(m_sweep >= tupi) { m_sweep = 0.0; m_nextmax = 0.02 + (flutterrandy * 0.98); }
                    --m_fcount;
                    // 2. high-pass for leaning out, input gain, first soft clip
                    for(int c = 0; c < 2; ++c)
                    {
                        Chan& ch = m_ch[c];
                        double& iir = m_flip ? ch.iirA : ch.iirB;
                        iir = iir * (1.0 - iirAmount) + x[c] * iirAmount;
                        x[c] -= iir;
                        x[c] *= inputgain;
                        x[c] = softClip(x[c]);
                    }
                    // 3. the tape shaping (the fast path; see the header comment for the slow path)
                    for(int c = 0; c < 2; ++c)
                    {
                        double& fast = m_flip ? m_ch[c].fastA : m_ch[c].fastB;
                        fast = fast / fastTaper;
                        fast += x[c];
                        x[c] = fast;
                    }
                    for(int c = 0; c < 2; ++c)
                    {
                        Chan& ch = m_ch[c];
                        x[c] /= fastTaper;
                        x[c] /= lowspeedscale;
                        x[c] = softClip(x[c]);
                        // 4. slew based noise: cross-fade towards the previous dry sample
                        const double rnd = awmath::unit(m_ch[1].seed);
                        const double randy = (0.55 + tempRandy + (rnd * tempRandy)) * noise;
                        x[c] *= (1.0 - randy);
                        x[c] += ch.prevInput * randy;
                        ch.prevInput = dry[c];
                        // 5. output gain
                        x[c] *= outputgain;
                    }
                    m_flip = !m_flip;
                    awmath::xorshift(m_ch[0].seed); awmath::xorshift(m_ch[1].seed);
                    l[i] = float(x[0]); r[i] = float(x[1]);
                }
                m_in = m_inTarget; m_out = m_outTarget; m_noise = m_noiseTarget;
                settle();
            }

            [[nodiscard]] bool tailActive() const override { return m_tail; }

        private:
            struct Chan
            {
                double iirA = 0.0, iirB = 0.0, fastA = 0.0, fastB = 0.0, prevInput = 0.0;
                std::array<double, 100> fl{};
                uint32_t seed = 1;
            };

            // Once everything is below -140 dB the memory is zeroed and the processor may sleep.
            void settle()
            {
                double peak = 0.0;
                for(const Chan& c : m_ch)
                {
                    peak = std::max({peak, std::fabs(c.iirA), std::fabs(c.iirB), std::fabs(c.fastA), std::fabs(c.fastB), std::fabs(c.prevInput)});
                    for(const double v : c.fl) peak = std::max(peak, std::fabs(v));
                }
                if(peak < 1e-7)
                {
                    for(auto& c : m_ch) { const uint32_t s = c.seed; c = Chan{}; c.seed = s; }
                    m_tail = false;
                }
                else m_tail = true;
            }

            static double softClip(const double x)
            {
                double b = std::fabs(x);
                if(b > 1.57079633) b = 1.57079633;
                b = awmath::sinQuarter(b);
                return x > 0.0 ? b : -b;
            }

            void design()
            {
                m_inTarget = std::pow(10.0, double(m_values[cassetteInput]) / 20.0);
                m_outTarget = std::pow(10.0, double(m_values[cassetteOutput]) / 20.0);
                m_ips = double(m_values[cassetteHigh]) * 1.1;   // upstream: (knob law 1.5..150) * 1.1, "slight correction to dial in convincing ips settings"
                m_lps = double(m_values[cassetteLow]) * 1.1;
                m_flutter = double(m_values[cassetteFlutter]) / 100.0;
                m_noiseTarget = double(m_values[cassetteNoise]) / 100.0 * 0.5;
            }

            std::array<float, 6> m_values{cassetteParams[0].def, cassetteParams[1].def, cassetteParams[2].def, cassetteParams[3].def, cassetteParams[4].def, cassetteParams[5].def};
            double m_scale = 1.0;
            double m_in = 1.0, m_inTarget = 1.0, m_out = 1.0, m_outTarget = 1.0, m_noise = 0.25, m_noiseTarget = 0.25;
            double m_ips = 18.0, m_lps = 18.0, m_flutter = 0.5;
            bool m_flip = false, m_tail = false;
            int m_fcount = 0;
            double m_sweep = 0.0, m_rateof = 0.5, m_nextmax = 0.5;
            std::array<Chan, 2> m_ch{};
        };
    }
}
