#pragma once
// Our port of the Airwindows SmoothEQ2, low-mid band only, as the De-mud insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0,
// docs/PROVENANCE.md "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M44 with Radek's decision 2026-10-24). The upstream *Proc.cpp is
// vendored for the port test only (engine/third_party/airwindows/); this file is written for the engine.
// What SmoothEQ2 does (read from the source): four bands (Bass, Low-mid, High-mid, High) are split by three crossovers whose edges come from the
// four F knobs (HighF, HMidF, LMidF, BassF). Each crossover is three Bessel-like low-pass biquads (the Q of the three stages is 2.2470, 0.8019 and
// 0.5550 times the crossover's Q) followed by a one-pole exponential low-pass; the band below the low-pass is the low-pass output and the band above is
// the input minus it, so the four bands add back to the input. Each band has a gain (1 + g |g|^2 with g = (knob - 0.5) * 2) and the output is the
// sum. The low-mid band is the one between the Bass edge and the Mid edge.
// De-mud: only the low-mid gain moves, the other three stay at exactly 1.
//  * Amount [LMid] 0..100 %: the cut depth of the low-mid band. The band gain is applied in all four stages of the cascade, so it compounds: the knob
//    is derived so the band gain is 10^(-1.5 Amount / 2000) per stage, 0 to -1.5 dB, which is about -8 to -9 dB at the centre of the cut at 100 % (measured
//    in fnaBusInsertTest). Deeper settings make the cascade ring: the cut becomes a narrow notch and the sides lift by several dB.
//  * Freq [LMidF and its neighbours] 200..500 Hz, default 300: the centre of the band. The band edges are 0.7 Freq (Bass edge) and 2.8 Freq (Mid
//    edge), two octaves wide; the cut it makes is centred a little under Freq and lifts the sound above it by 1 to 2 dB. SmoothEQ2 has no direct edge control: the edges follow from HighF = 0.75 + (3 E + F) / 8, BassF = 0.25 + (G + 3 H) / 8 and
//    MidF = (HighF + BassF) / 2 + (F + G) / 8 (E..H in -0.5..0.5, cube law 20000 x f^3 Hz), so the port solves them: the treble knob E is held at -0.5
//    (the High crossover stays above the Mid edge, near 2.8 kHz), G = F so the Mid Q is 1, and F and H are solved from the two edges (deMudKnobs).
// Port changes: no dither and no tiny-noise line, a non-finite sample reads as 0 and a huge one is held at +-1000, Amount and Freq glide over each block
// (the coefficients are recomputed only while one of them moves), the filter memories are cleared when the slot wakes from neutral and when a silent
// input has let them decay under 1e-9 (the tail ends). Amount 0 is neutral (slot skipped). No latency.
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
        inline constexpr uint16_t kindInsertDeMud = 41;

        enum DeMudParam : uint16_t { deMudAmount = 0, deMudFreq = 1 };

        inline constexpr std::array<ParamSpec, 2> deMudParams{{
            {deMudAmount, "amount", 0, 100, 40, 0.0f, ParamSpec::Lin},
            {deMudFreq, "frequency", 200, 500, 300, 0.0f, ParamSpec::Log},
        }};

        // The eight upstream knob values (A..H) for an Amount (percent) and a Freq (Hz); the port test uses them for the reference.
        struct DeMudKnobs { float a, b, c, d, e, f, g, h; };
        inline DeMudKnobs deMudKnobs(const double amountPercent, const double freqHz)
        {
            const double amount = std::clamp(amountPercent, 0.0, 100.0), freq = std::clamp(freqHz, 200.0, 500.0);
            const double gain = std::pow(10.0, -(1.5 * amount / 100.0) / 20.0);
            const double x = std::cbrt(std::max(0.0, 1.0 - gain));
            const double bassT = std::cbrt(freq * 0.7 / 20000.0), midT = std::cbrt(freq * 2.8 / 20000.0);
            const double f = std::clamp((midT - 0.28125 - bassT / 2.0) * 3.2, -0.5, 0.5);   // E = -0.5, G = F
            const double h = std::clamp(((bassT - 0.25) * 8.0 - f) / 3.0, -0.5, 0.5);
            return {0.5f, 0.5f, float(0.5 - 0.5 * x), 0.5f, 0.0f, float(0.5 + f), float(0.5 + f), float(0.5 + h)};
        }

        class DeMudProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                reset();
                return true;
            }

            void reset() override
            {
                m_amount.cur = m_amount.target;
                m_freq.cur = m_freq.target;
                clearState();
                m_idle = false;
                m_quiet = 0;
                derive();
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id == deMudAmount) m_amount.target = std::clamp<double>(value, deMudParams[0].min, deMudParams[0].max);
                else if(id == deMudFreq) m_freq.target = std::clamp<double>(value, deMudParams[1].min, deMudParams[1].max);
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_idle) { clearState(); m_idle = false; }   // woke from neutral: start from clean memories
                const double a = glideCoefficient(m_rate, n);
                if(m_amount.step(a) | m_freq.step(a)) derive();
                float in = 0.0f;
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double inL = awmath::sanitise(l[k]), inR = awmath::sanitise(r[k]);
                    in = std::max({in, std::fabs(float(inL)), std::fabs(float(inR))});
                    l[k] = float(channel(0, inL));
                    r[k] = float(channel(1, inR));
                }
                if(in > 0.0f) m_quiet = 0;
                else
                {
                    m_quiet += n;
                    if(m_quiet >= 64 && memoryPeak() < 1e-9) clearState();   // a silent input has let everything decay: the tail ends
                }
                if(m_amount.cur == 0.0 && m_amount.target == 0.0) m_idle = true;
            }

            [[nodiscard]] bool tailActive() const override
            {
                return m_amount.cur != m_amount.target || m_freq.cur != m_freq.target || memoryPeak() >= 1e-9;
            }
            [[nodiscard]] bool neutral() const override { return m_amount.cur == 0.0 && m_amount.target == 0.0; }

        private:
            struct Biquad { double a0 = 0, a1 = 0, a2 = 0, b1 = 0, b2 = 0; double s1[2] = {0, 0}, s2[2] = {0, 0}; };

            void clearState()
            {
                for(auto& xo : m_bq) for(auto& b : xo) { b.s1[0] = b.s1[1] = b.s2[0] = b.s2[1] = 0.0; }
                for(auto& v : m_iir) v = 0.0;
            }
            [[nodiscard]] double memoryPeak() const
            {
                double p = 0.0;
                for(const auto& xo : m_bq) for(const auto& b : xo) p = std::max({p, std::fabs(b.s1[0]), std::fabs(b.s1[1]), std::fabs(b.s2[0]), std::fabs(b.s2[1])});
                for(const double v : m_iir) p = std::max(p, std::fabs(v));
                return p;
            }

            // Upstream's coefficient block for the knob values A..H (only the low-mid gain is not 1).
            void derive()
            {
                const DeMudKnobs k = deMudKnobs(m_amount.cur, m_freq.cur);
                double lowmidGain = (double(k.c) - 0.5) * 2.0;
                m_lowmidGain = 1.0 + (lowmidGain * std::fabs(lowmidGain) * std::fabs(lowmidGain));
                const double trebleRef = double(k.e) - 0.5, highmidRef = double(k.f) - 0.5, lowmidRef = double(k.g) - 0.5, bassRef = double(k.h) - 0.5;
                const double highF = 0.75 + ((trebleRef + trebleRef + trebleRef + highmidRef) * 0.125);
                const double bassF = 0.25 + ((lowmidRef + bassRef + bassRef + bassRef) * 0.125);
                const double midF = (highF * 0.5) + (bassF * 0.5) + ((highmidRef + lowmidRef) * 0.125);
                const double q[3] = {std::max(std::min(1.0 + (highmidRef - trebleRef), 4.0), 0.125),   // highQ
                                     std::max(std::min(1.0 + (lowmidRef - highmidRef), 4.0), 0.125),   // midQ
                                     std::max(std::min(1.0 + (bassRef - lowmidRef), 4.0), 0.125)};     // lowQ
                const double edge[3] = {highF, midF, bassF};
                constexpr double stageQ[3] = {2.24697960, 0.80193774, 0.55495813};
                for(int x = 0; x < 3; ++x)
                {
                    const double hz = std::pow(edge[x], 3) * 20000.0;
                    const double f = std::max(std::min(hz / m_rate, 0.4999), 0.00025);
                    for(int s = 0; s < 3; ++s)
                    {
                        const double reso = stageQ[s] * q[x];
                        const double K = std::tan(3.14159265358979323846 * f);
                        const double norm = 1.0 / (1.0 + K / reso + K * K);
                        Biquad& b = m_bq[x][s];
                        b.a0 = K * K * norm; b.a1 = 2.0 * b.a0; b.a2 = b.a0;
                        b.b1 = 2.0 * (K * K - 1.0) * norm;
                        b.b2 = (1.0 - K / reso + K * K) * norm;
                    }
                    const double omega = 2.0 * 3.14159265358979323846 * (hz / m_rate);
                    const double K = 2.0 - std::cos(omega);
                    m_coef[x] = -std::sqrt((K * K) - 1.0) + K;
                }
            }

            // One biquad low-pass step (transposed direct form II, upstream's order of operations).
            static double lowpass(Biquad& b, const int ch, const double x)
            {
                const double out = (x * b.a0) + b.s1[ch];
                b.s1[ch] = (x * b.a1) - (out * b.b1) + b.s2[ch];
                b.s2[ch] = (x * b.a2) - (out * b.b2);
                return out;
            }

            double channel(const int ch, const double input)
            {
                double treble = input, highmid, lowmid, bass;
                for(int s = 0; s < 3; ++s)   // three stages of the three crossovers
                {
                    highmid = lowpass(m_bq[0][s], ch, treble); treble -= highmid;
                    lowmid = lowpass(m_bq[1][s], ch, highmid); highmid -= lowmid;
                    bass = lowpass(m_bq[2][s], ch, lowmid); lowmid -= bass;
                    treble = (bass * 1.0) + (lowmid * m_lowmidGain) + (highmid * 1.0) + (treble * 1.0);
                }
                double* iir = m_iir.data() + ch * 3;   // the fourth stage, the exponential filters
                iir[0] = (iir[0] * m_coef[0]) + (treble * (1.0 - m_coef[0]));
                highmid = iir[0]; treble -= highmid;
                iir[1] = (iir[1] * m_coef[1]) + (highmid * (1.0 - m_coef[1]));
                lowmid = iir[1]; highmid -= lowmid;
                iir[2] = (iir[2] * m_coef[2]) + (lowmid * (1.0 - m_coef[2]));
                bass = iir[2]; lowmid -= bass;
                return (bass * 1.0) + (lowmid * m_lowmidGain) + (highmid * 1.0) + (treble * 1.0);
            }

            double m_rate = 44100.0;
            Glide m_amount{40.0, 40.0}, m_freq{300.0, 300.0};   // percent, Hz (the row defaults)
            double m_lowmidGain = 1.0;
            std::array<std::array<Biquad, 3>, 3> m_bq{};   // [crossover: high, mid, low][stage]
            std::array<double, 3> m_coef{};
            std::array<double, 6> m_iir{};   // [channel][high, mid, low]
            bool m_idle = false;
            uint32_t m_quiet = 0;
        };
    }
}
