#pragma once
// Slot 9, De-esser (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, milestone M12): own split-band de-esser at the end of the chain, before the limiter.
//   Detector   a band-pass (RBJ, Q 1) at Freq, stereo-linked (the larger of the two channels), a peak follower with 0.5 ms attack and 60 ms release.
//   Split      low = two cascaded one-pole low-passes at Freq (an LR2 low side), high = input - low, so the two bands add back to the input exactly.
//   Gain       only the high band is turned down: out = input - (1 - g) * high. Kicks and bass never duck.
// De-ess 0..100 % sets both the ratio (1:1 .. 10:1 above a fixed band threshold of -32 dB) and the deepest reduction (0 .. 15 dB).
// The gain is computed once per block (a block is 0.7 ms) from the follower and ramped across the block, so there is no libm per sample.
// Exact bypass at 0 %. Meter: the deepest reduction of the last block in dB.
// Model 1, Smooth (SmoothDeEsserProcessor, below), is our port of the Airwindows DeBess detector and gain law: no band split and no fixed threshold.
#include "fnaInternalLevel.h"
#include "fnaMixProcessor.h"

#include <array>
#include <cmath>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindDeEsser = 13;
        enum DeEsserParam : uint16_t { deAmount = 0, deFreq = 1 };
        inline constexpr std::array<ParamSpec, 2> deEsserParams{{
            {deAmount, "de-ess", 0, 100, 0, 5.0f, ParamSpec::Lin},         // percent
            {deFreq, "freq", 3000, 10000, 6000, 5.0f, ParamSpec::Log},    // Hz
        }};

        class DeEsserProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_attack = 1.0 - std::exp(-1.0 / (0.0005 * rate));
                m_release = 1.0 - std::exp(-1.0 / (0.060 * rate));
                m_amt.cur = m_amt.target; m_freq.cur = m_freq.target;
                reset();
                return true;
            }
            void reset() override
            {
                clearState();
                m_gain = 1.0; m_grDb = 0.0f;
                design();
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id == deAmount)
                {
                    m_amt.target = std::clamp(double(value), 0.0, 100.0);
                    if(m_amt.cur == 0.0) { m_freq.cur = m_freq.target; design(); }   // coming from off: no sweep from an old frequency
                }
                else if(id == deFreq)
                {
                    m_freq.target = std::clamp(double(value), 3000.0, 10000.0);
                    if(m_amt.cur == 0.0) m_freq.cur = m_freq.target;
                }
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) { clearState(); m_gain = 1.0; m_grDb = 0.0f; return; }
                const double a = glideCoefficient(m_rate, n, 5.0);
                bool moved = m_amt.step(a);
                moved = m_freq.step(a) || moved;
                if(moved) design();
                // Pass 1: the detector over the block.
                double env = m_env;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double x = std::max(std::fabs(run(m_bpL, double(l[i]))), std::fabs(run(m_bpR, double(r[i]))));
                    env += (x - env) * (x > env ? m_attack : m_release);
                }
                m_env = env;
                double target = 1.0, grDb = 0.0;
                if(env > m_thresholdLin)
                {
                    const double over = 20.0 * std::log10(env) - thresholdDb;
                    grDb = std::min(m_maxGr, over * (1.0 - 1.0 / m_ratio));
                    target = std::pow(10.0, -grDb / 20.0);
                }
                // Pass 2: split and apply, the gain ramped linearly across the block.
                const double g0 = m_gain, step = (target - g0) / double(n);
                double g = g0;
                for(uint32_t i = 0; i < n; ++i)
                {
                    g += step;
                    const double xl = l[i], xr = r[i];
                    const double lowL = lp(m_lp2L, lp(m_lp1L, xl)), lowR = lp(m_lp2R, lp(m_lp1R, xr));
                    const double k = 1.0 - g;
                    l[i] = float(xl - k * (xl - lowL));
                    r[i] = float(xr - k * (xr - lowR));
                }
                m_gain = target;
                m_grDb = float(grDb);
                if(!std::isfinite(env + m_bpL.z1 + m_bpR.z1 + m_lp1L.s + m_lp2L.s + m_lp1R.s + m_lp2R.s))
                { clearState(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); m_gain = 1.0; m_grDb = 0.0f; ++m_faults; }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            [[nodiscard]] bool neutral() const override { return m_amt.settledAtZero(); }
            // Deepest reduction of the last block in dB (>= 0).
            [[nodiscard]] float reductionDb() const { return m_grDb; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }

        private:
            // 22 dB under a default hit's peak (gain fix 4: it was a bare -32 dBFS against the old -10 dBFS voicing, the same distance; one mechanism, fnaInternalLevel.h).
            static constexpr double thresholdDb = double(mix::internalNominalDbfs) - 22.0;
            struct Biquad { double b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; };   // band-pass: b1 = 0
            struct OnePole { double s = 0; };
            static double run(Biquad& q, const double x)   // transposed direct form II
            {
                const double y = q.b0 * x + q.z1;
                q.z1 = -q.a1 * y + q.z2;
                q.z2 = q.b2 * x - q.a2 * y;
                return y;
            }
            double lp(OnePole& p, const double x) const   // TPT one-pole low-pass
            {
                const double v = (x - p.s) * m_lpA;
                const double y = v + p.s;
                p.s = y + v;
                return y;
            }
            void clearState()
            {
                m_bpL.z1 = m_bpL.z2 = m_bpR.z1 = m_bpR.z2 = 0.0;
                m_lp1L.s = m_lp2L.s = m_lp1R.s = m_lp2R.s = 0.0;
                m_env = 0.0;
            }
            void design()
            {
                constexpr double pi = 3.14159265358979323846;
                const double fc = std::clamp(m_freq.cur, 3000.0, 10000.0);
                const double w = 2.0 * pi * fc / m_rate, alpha = std::sin(w) / 2.0, c = std::cos(w), a0 = 1.0 + alpha;   // Q 1
                for(Biquad* q : {&m_bpL, &m_bpR}) { q->b0 = alpha / a0; q->b2 = -alpha / a0; q->a1 = -2.0 * c / a0; q->a2 = (1.0 - alpha) / a0; }
                const double g = std::tan(std::min(pi * fc / m_rate, 1.5));
                m_lpA = g / (1.0 + g);
                const double amt = m_amt.cur / 100.0;
                m_ratio = 1.0 + 9.0 * amt;
                m_maxGr = 15.0 * amt;
                m_thresholdLin = std::pow(10.0, thresholdDb / 20.0);
            }
            double m_rate = 44100.0, m_attack = 0.0, m_release = 0.0, m_lpA = 0.5, m_ratio = 1.0, m_maxGr = 0.0, m_thresholdLin = 0.025;
            double m_env = 0.0, m_gain = 1.0;
            float m_grDb = 0.0f;
            Glide m_amt, m_freq{6000.0, 6000.0};
            Biquad m_bpL, m_bpR;
            OnePole m_lp1L, m_lp2L, m_lp1R, m_lp2R;
            uint32_t m_faults = 0;
        };

        // Slot 9 model 1, "Smooth": our port of Airwindows DeBess (MIT; the original is vendored for tests only, engine/third_party/airwindows/DeBessProc.cpp).
        // What upstream really does (read from its source, not its description): per channel and per sample it keeps a history of up to 40 samples, builds
        // "slews of slews" (the change of the change of the signal, squared and scaled), multiplies the ones that are below 1 into one sense value (a fast edge
        // makes every term large; smooth audio makes it tiny), turns it into a ratio that follows the sense with speed 0.1 / Sharp, and caps it at Depth.
        // The audio is then one-pole low-passed (Filter) and only the part above that low-pass is divided by the ratio: out = low + (in - low) / ratio.
        // There is no threshold, no band-pass and no look-ahead. Left and right run on their own (not linked). Two interleaved ratio and low-pass pairs
        // alternate sample by sample (upstream's "flip"), kept as they are; the second pair tests the first pair's ratio, also kept (the results are equal to upstream).
        // Upstream knobs: Intense, Sharp, Depth, Filter, Sense. Here: De-ess = Intense (0..100 %, upstream's own power-5 law), Freq = Filter as the one-pole's
        // cutoff (D = 1 - exp(-2 pi f / rate)), Depth = 1 / (1 + 4 De-ess) so the same knob also sets how far it may turn the highs down (at most 14 dB at 100 %), Sharp 0.5 fixed, Sense (the "Vox" monitor) not offered. Dropped: the two dither lines and
        // the below-1e-23 noise line. Exact bypass at 0 %. Meter: the deepest ratio of the last block in dB.
        class SmoothDeEsserProcessor final : public MixProcessor
        {
        public:
            static constexpr double sharp = 0.5;
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_amt.cur = m_amt.target; m_freq.cur = m_freq.target;
                reset();
                return true;
            }
            void reset() override { clearState(); m_grDb = 0.0f; }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id == deAmount) m_amt.target = std::clamp(double(value), 0.0, 100.0);
                else if(id == deFreq)
                {
                    m_freq.target = std::clamp(double(value), 3000.0, 10000.0);
                    if(m_amt.cur == 0.0) m_freq.cur = m_freq.target;
                }
                if(m_amt.cur == 0.0 && id == deAmount) m_freq.cur = m_freq.target;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) { clearState(); m_grDb = 0.0f; return; }
                const double a = glideCoefficient(m_rate, n, 5.0);
                m_amt.step(a); m_freq.step(a);
                constexpr double pi = 3.14159265358979323846;
                const double intensity = std::pow(m_amt.cur / 100.0, 5) * (8192.0 / (m_rate / 44100.0));
                const double iirAmount = 1.0 - std::exp(-2.0 * pi * m_freq.cur / m_rate);
                constexpr double sharpness = sharp * 40.0;
                // Depth follows De-ess: the knob is 1 / (1 + 4 a), so the ratio cap runs from 1:1 (nothing) to 5:1 (14 dB) as De-ess goes 0..100 %
                const double speed = 0.1 / sharpness, depth = 1.0 / (1.0 / (1.0 + 4.0 * m_amt.cur / 100.0) + 0.0001);
                double worst = 1.0;
                for(uint32_t i = 0; i < n; ++i)
                {
                    l[i] = float(channel(m_l, double(l[i]), intensity, speed, depth, iirAmount, worst));
                    r[i] = float(channel(m_r, double(r[i]), intensity, speed, depth, iirAmount, worst));
                    m_flip = !m_flip;
                }
                m_grDb = worst > 1.0 ? float(20.0 * std::log10(worst)) : 0.0f;
                if(!std::isfinite(m_l.iirA + m_l.iirB + m_r.iirA + m_r.iirB + m_l.ratioA + m_l.ratioB + m_r.ratioA + m_r.ratioB))
                { clearState(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); m_grDb = 0.0f; ++m_faults; }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            // Off and the ratios back to 1 (they fall to 0 within a few ms once Intense is 0).
            [[nodiscard]] bool neutral() const override { return m_amt.settledAtZero() && m_l.ratioA <= 1.0 && m_l.ratioB <= 1.0 && m_r.ratioA <= 1.0 && m_r.ratioB <= 1.0; }
            [[nodiscard]] float reductionDb() const { return m_grDb; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }

        private:
            // Sharp is fixed at 0.5, so upstream's history is always 20 samples long. Upstream shifts 20 samples and rebuilds 18 slews of slews every sample; the
            // same numbers are kept here without the rebuild: a slew of slews of x steps ago is the newest one of (x - 2) samples ago (s[x] is the input x - 1
            // samples old), so only the newest (m2) and its differences (d) are computed and the rest is shifted. The values and the order of the products are upstream's.
            static constexpr int depthM = 18, depthD = 17;
            struct Chan { double s1, s2, s3, m2[depthM], d[depthD], iirA, iirB, ratioA, ratioB; };
            double channel(Chan& c, double in, const double intensity, const double speed, const double depth, const double iirAmount, double& worst) const
            {
                double out = in;
                constexpr double sharpness = sharp * 40.0;
                c.s3 = c.s2; c.s2 = c.s1; c.s1 = in;
                const double m1 = (c.s1 - c.s2) * ((c.s1 - c.s2) / 1.3);
                const double m2 = (c.s2 - c.s3) * ((c.s1 - c.s2) / 1.3);
                for(int j = depthM - 1; j > 0; --j) c.m2[j] = c.m2[j - 1];
                c.m2[0] = m2;
                for(int j = depthD - 1; j > 0; --j) c.d[j] = c.d[j - 1];
                c.d[0] = std::fabs(c.m2[0] - c.m2[1]) * sharpness * sharpness;
                const double first = std::fabs(m1 - m2) * sharpness * sharpness;
                double sense = first;
                const double edge = std::fabs(c.m2[depthM - 1]) * sharpness * sharpness;   // the oldest slew has no neighbour (upstream's m[20] is never written)
                if(edge < 1.0) sense *= edge;
                for(int j = depthD - 1; j >= 0; --j) if(c.d[j] < 1.0) sense *= c.d[j];
                if(first < 1.0) sense *= first;
                sense = 1.0 + (intensity * intensity * sense);
                if(sense > intensity) sense = intensity;
                if(m_flip)
                {
                    c.iirA = (c.iirA * (1 - iirAmount)) + (in * iirAmount);
                    c.ratioA = (c.ratioA * (1.0 - speed)) + (sense * speed);
                    if(c.ratioA > depth) c.ratioA = depth;
                    if(c.ratioA > 1.0) { out = c.iirA + ((in - c.iirA) / c.ratioA); worst = std::max(worst, c.ratioA); }
                }
                else
                {
                    c.iirB = (c.iirB * (1 - iirAmount)) + (in * iirAmount);
                    c.ratioB = (c.ratioB * (1.0 - speed)) + (sense * speed);
                    if(c.ratioB > depth) c.ratioB = depth;
                    if(c.ratioA > 1.0) { out = c.iirB + ((in - c.iirB) / c.ratioB); worst = std::max(worst, c.ratioB); }   // upstream tests ratioA here
                }
                return out;
            }
            void clearState()
            {
                for(Chan* c : {&m_l, &m_r})
                {
                    c->s1 = c->s2 = c->s3 = c->iirA = c->iirB = 0.0; c->ratioA = c->ratioB = 1.0;
                    std::fill(std::begin(c->m2), std::end(c->m2), 0.0); std::fill(std::begin(c->d), std::end(c->d), 0.0);
                }
                m_flip = false;
            }
            double m_rate = 44100.0;
            Glide m_amt, m_freq{6000.0, 6000.0};
            Chan m_l{}, m_r{};
            bool m_flip = false;
            float m_grDb = 0.0f;
            uint32_t m_faults = 0;
        };
    }
}
