#pragma once
// VA-2 (machine id 192, key va-2, docs/machines/va-2.md, review docs/machines/va-2.review.md): our own virtual-analog voice in the style of a
// ladder-filter synthesiser (docs/MACHINES.md (VA-2: independent virtual-analog machine, plan (2026-10-30)), stage 5). Written from published
// methods only, no firmware, no tables, no third-party code (docs/PROVENANCE.md, VA-2 rows):
//   * oscillators: band-limited step and ramp corrections (polyBLEP, Valimaki and Huovilainen 2007; the four-point form from the integrated
//     cubic B-spline, Valimaki, Pekonen and Nam 2012; polyBLAMP for slope changes, Esqueda, Valimaki and Bilbao 2016), applied per event with a
//     two-sample look-back so every edge (wrap, pulse edge, triangle corner, hard-sync reset) is corrected at its exact fractional time;
//     triangle -> saw -> square -> narrow pulse morph, hard sync to a master at the note's pitch
//   * filter: a four-pole ladder in the topology-preserving (zero-delay-feedback) form (Zavalishin, The Art of VA Filter Design, 2012/2018,
//     ch. 3 and 5), with the drive nonlinearity (tanh) at the input node inside the feedback loop (Huovilainen 2004: the saturating input
//     stage of the transistor ladder), so resonance self-oscillates at a bounded level
//   * the whole voice runs at twice the output rate and a 79-tap Kaiser-windowed half-band polyphase decimator brings it down (own design;
//     20 multiplies per output sample, was a 127-tap FIR with 64)
//   * ADSR amplitude and filter envelopes (one-pole segments), unison up to four oscillators with detune, analog drift (own seeded xorshift32),
//     glide, cutoff key tracking
// The audio path allocates nothing, takes no locks and calls no libm anywhere: the control tick (every 32 oversampled samples) uses polynomial exp2
// and a rational tan (fastExp2, fastLadderG below), and the filter coefficients are interpolated linearly across the tick.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fna
{
    namespace va2
    {
        constexpr int maxUnison = 4;
        constexpr int controlTick = 32;  // oversampled samples per control update (16 output samples, 0.36 ms at 44.1 kHz)

        // Own xorshift32: drift and unison phases. A fixed seed per voice, so a render repeats bit for bit.
        struct Rng
        {
            uint32_t s = 0x9e3779b9u;
            float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(int32_t(s)) * (1.0f / 2147483648.0f); }   // [-1, 1)
        };

        // tanh by a rational fit, exact at 0 and clamped at +-3 (monotone, continuous, |error| < 0.025)
        inline float softClip(const float x)
        {
            if(x <= -3.0f) return -1.0f;
            if(x >= 3.0f) return 1.0f;
            const float x2 = x * x;
            return x * (27.0f + x2) / (27.0f + 9.0f * x2);
        }

        // 2^x without libm: the integer part into the float exponent, the fraction (-0.5..0.5) by a degree-5 minimax polynomial. Relative error 1e-7 for the polynomial, 2.5e-7 measured with the float rounding
        // (0.0004 cent as a pitch, float epsilon as a cutoff). |x| is clamped to 100.
        inline float fastExp2(float x)
        {
            x = std::clamp(x, -100.0f, 100.0f);
            const float r = std::floor(x + 0.5f);
            const float f = x - r;
            const float p = 1.00000008f + f * (0.69314721f + f * (0.24022107f + f * (0.05550327f + f * (0.00967604f + f * 0.00134004f))));
            const int32_t bits = (int32_t(r) + 127) << 23;
            float scale;
            std::memcpy(&scale, &bits, sizeof scale);
            return p * scale;
        }
        // tan(a) for a in (0, pi/2) without libm: a [4/4] Pade on 0..pi/4 (relative error <= 1.4e-8), the cotangent identity above it.
        inline float fastTan(const float a)
        {
            constexpr float quarter = 0.78539816339744831f, half = 1.5707963267948966f;
            const bool high = a > quarter;
            const float x = high ? half - a : a;
            const float x2 = x * x;
            const float t = x * (945.0f - 105.0f * x2 + x2 * x2) / (945.0f - 420.0f * x2 + 15.0f * x2 * x2);
            return high ? 1.0f / t : t;
        }

        struct Shape
        {
            float tri = 0.0f, saw = 1.0f, pulse = 0.0f;   // mix weights
            float width = 0.5f;                            // pulse width (high part), 0.05..0.5
            float syncRatio = 1.0f;                        // slave : master; sync is on when > 1
        };

        // The four-point residuals (integrated cubic B-spline). blep: the band-limited unit step minus the ideal step, at t samples from the edge
        // (support -2..2, odd); blamp: the band-limited unit ramp minus the ideal ramp (even). Exact polynomials, no table.
        inline float bsplineCdf(const float t)   // t in [-2, 0]
        {
            if(t <= -1.0f) { const float u = t + 2.0f; return u * u * u * u * (1.0f / 24.0f); }
            const float t2 = t * t;
            return 0.5f + t * (2.0f / 3.0f) - t2 * t * (1.0f / 3.0f) - t2 * t2 * 0.125f;
        }
        inline float blep(const float t) { return t < 0.0f ? bsplineCdf(std::max(t, -2.0f)) : -bsplineCdf(std::max(-t, -2.0f)); }
        inline float blamp(float t)
        {
            t = -std::fabs(t);
            if(t <= -2.0f) return 0.0f;
            if(t <= -1.0f) { const float u = t + 2.0f; return u * u * u * u * u * (1.0f / 120.0f); }
            const float t2 = t * t;
            return 28.0f / 120.0f + t * 0.5f + t2 * (1.0f / 3.0f) - t2 * t2 * (1.0f / 12.0f) - t2 * t2 * t * (1.0f / 40.0f);
        }

        // One oscillator. Each step advances one (oversampled) sample and returns the sample TWO steps back with every correction of the events
        // around it (two-sample latency): an event at fraction tau after sample n-1 adds the residuals to samples n-2, n-1, n and n+1.
        class Osc
        {
        public:
            void reset(const float phase) { m_p = phase; m_master = 0.0f; m_naive = {}; m_corr = {}; m_primed = 0; }

            float step(const float dt, const Shape& s)
            {
                const bool sync = s.syncRatio > 1.0001f;
                const float dts = std::min(sync ? dt * s.syncRatio : dt, 0.25f);
                if(sync)
                {
                    const float mn = m_master + dt;
                    if(mn >= 1.0f)
                    {
                        const float tauR = std::clamp((1.0f - m_master) / dt, 1.0e-6f, 1.0f);
                        float pr = m_p + tauR * dts;
                        segment(m_p, pr, 0.0f, dts, s);
                        if(pr >= 1.0f) pr -= 1.0f;
                        const float before = naive(pr, s), after = naive(0.0f, s);
                        const float slopeBefore = (pr < 0.5f ? 4.0f : -4.0f) * dts * s.tri, slopeAfter = 4.0f * dts * s.tri;
                        event(tauR, after - before, slopeAfter - slopeBefore);
                        const float pb = (1.0f - tauR) * dts;
                        segment(0.0f, pb, tauR, dts, s);
                        m_p = pb;
                        m_master = mn - 1.0f;
                        return emit(s);
                    }
                    m_master = mn;
                }
                float pb = m_p + dts;
                segment(m_p, pb, 0.0f, dts, s);
                if(pb >= 1.0f) pb -= 1.0f;
                m_p = pb;
                return emit(s);
            }
            [[nodiscard]] float phase() const { return m_p; }

            static float naive(const float p, const Shape& s)
            {
                const float tri = p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p;
                const float saw = 2.0f * p - 1.0f;
                const float pul = (p < s.width ? 1.0f : -1.0f) - (2.0f * s.width - 1.0f);   // DC removed
                return s.tri * tri + s.saw * saw + s.pulse * pul;
            }

        private:
            // A jump J (new - old) and a slope change D (per sample) at fraction tau in (0, 1] after the previous sample.
            void event(const float tau, const float jump, const float slope)
            {
                for(int k = 0; k < 4; ++k)
                {
                    const float t = float(k - 1) - tau;   // samples n-2, n-1, n, n+1 relative to the edge
                    m_corr[size_t(k)] += jump * blep(t) + slope * blamp(t);
                }
            }
            // The events of the phase segment (pa, pb] that starts at time t0 inside the sample (pb < pa + 0.25 <= 1.25).
            void segment(const float pa, const float pb, const float t0, const float dts, const Shape& s)
            {
                const auto at = [&](const float e) { return std::clamp(t0 + (e - pa) / dts, 1.0e-6f, 1.0f); };
                if(s.tri != 0.0f && pa < 0.5f && 0.5f <= pb) event(at(0.5f), 0.0f, -8.0f * dts * s.tri);
                if(s.pulse != 0.0f && pa < s.width && s.width <= pb) event(at(s.width), -2.0f * s.pulse, 0.0f);
                if(pa < 1.0f && 1.0f <= pb) event(at(1.0f), 2.0f * (s.pulse - s.saw), 8.0f * dts * s.tri);
                if(s.pulse != 0.0f && pa < 1.0f + s.width && 1.0f + s.width <= pb) event(at(1.0f + s.width), -2.0f * s.pulse, 0.0f);
            }
            float emit(const Shape& s)
            {
                const float out = m_primed >= 2 ? m_naive[0] + m_corr[0] : 0.0f;
                m_naive[0] = m_naive[1]; m_naive[1] = naive(m_p, s);
                m_corr[0] = m_corr[1]; m_corr[1] = m_corr[2]; m_corr[2] = m_corr[3]; m_corr[3] = 0.0f;
                if(m_primed < 2) ++m_primed;
                return out;
            }

            float m_p = 0.0f, m_master = 0.0f;
            std::array<float, 2> m_naive{};   // samples n-2, n-1
            std::array<float, 4> m_corr{};    // corrections of samples n-2, n-1, n, n+1
            int m_primed = 0;
        };

        // The ladder's per-sample factors of one cutoff G = g / (1 + g) and resonance k; the voice interpolates them linearly across a control tick.
        struct LadderCoef
        {
            float G = 0.0f, b = 1.0f, G2 = 0.0f, G3 = 0.0f, G4 = 0.0f, inv = 1.0f;   // b = 1 - G, Gn = G^n, inv = 1 / (1 + k G^4)
            static LadderCoef make(const float G, const float k)
            {
                LadderCoef c;
                c.G = G; c.b = 1.0f - G; c.G2 = G * G; c.G3 = c.G2 * G; c.G4 = c.G2 * c.G2; c.inv = 1.0f / (1.0f + k * c.G4);
                return c;
            }
            void add(const LadderCoef& d) { G += d.G; b += d.b; G2 += d.G2; G3 += d.G3; G4 += d.G4; inv += d.inv; }
            static LadderCoef step(const LadderCoef& from, const LadderCoef& to, const float scale)
            {
                LadderCoef d;
                d.G = (to.G - from.G) * scale; d.b = (to.b - from.b) * scale; d.G2 = (to.G2 - from.G2) * scale;
                d.G3 = (to.G3 - from.G3) * scale; d.G4 = (to.G4 - from.G4) * scale; d.inv = (to.inv - from.inv) * scale;
                return d;
            }
        };

        // Four-pole ladder, TPT form. G = g / (1 + g), g = tan(pi fc / fs). The linear zero-delay solution estimates the output, the input
        // node u = tanh(x - k y4) (drive and feedback both inside the saturation), then the four one-pole stages run with u.
        class Ladder
        {
        public:
            void reset() { m_s = {}; }
            float process(const float x, const float G, const float k) { return processWith(x, LadderCoef::make(G, k), k); }
            float processWith(const float x, const LadderCoef& c, const float k)
            {
                const float S = c.G3 * c.b * m_s[0] + c.G2 * c.b * m_s[1] + c.G * c.b * m_s[2] + c.b * m_s[3];
                const float y4 = (c.G4 * x + S) * c.inv;
                float u = softClip(x - k * y4) + 1.0e-15f;   // the tiny offset keeps the recursions out of the denormal range
                for(auto& s : m_s)
                {
                    const float v = (u - s) * c.G;
                    const float y = v + s;
                    s = y + v;
                    u = y;
                }
                return u;
            }
            static float coefficient(const double cutoffHz, const double sampleRate)
            {
                const double g = std::tan(3.14159265358979323846 * std::min(cutoffHz, 0.45 * sampleRate) / sampleRate);
                return float(g / (1.0 + g));
            }
            // The same G from the cutoff as a fraction of the (oversampled) rate, 0..0.45, without libm (fastTan).
            static float coefficientFast(const float cutoffOverRate)
            {
                const float g = fastTan(3.14159265358979323846f * std::min(cutoffOverRate, 0.45f));
                return g / (1.0f + g);
            }
        private:
            std::array<float, 4> m_s{};
        };

        // 2:1 decimator: a 79-tap Kaiser-windowed (beta 8.5) half-band low-pass at the oversampled rate, in polyphase form. Half-band: every second tap
        // beside the centre is zero, so one output sample is the centre tap on the first input of the pair plus 20 symmetric pairs on the second, 21
        // multiplies (the 127-tap FIR it replaces took 64). Response (docs/machines/va-2.review.md): passband ripple 0.0009 dB
        // to 0.43 fs_out, -0.5 dB at 0.465, -6 dB at 0.5 (a half-band is always -6 dB at the half rate), -32 dB at 0.55 and at least -85 dB from 0.57
        // fs_out (the 127-tap FIR was -67 dB from 0.5 and -83 dB from 0.57, flat to 0.0058 dB). The partials between 0.5 and 0.57 fs_out that fold
        // into 0.43..0.5 fs_out (19..22 kHz at 44.1) are therefore attenuated less than before, everything that folds below 0.43 fs_out by >= 85 dB.
        // Group delay 39 oversampled samples = 19.5 output samples (was 31.5: 12 samples, 0.27 ms, earlier).
        class Decimator
        {
        public:
            static constexpr int taps = 79, centre = 39, pairs = 20, branch = 40;
            Decimator()
            {
                const auto i0 = [](const double x) { double sum = 1.0, term = 1.0; for(int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; } return sum; };
                constexpr double beta = 8.5, pi = 3.14159265358979323846;
                double h[taps], total = 0.0;
                for(int n = 0; n < taps; ++n)
                {
                    const double m = n - centre;
                    const double sinc = m == 0 ? 0.5 : (std::fmod(std::fabs(m), 2.0) == 0.0 ? 0.0 : std::sin(0.5 * pi * m) / (pi * m));   // half-band: zero at even m
                    const double r = m / centre;
                    h[n] = sinc * i0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0(beta);
                    total += h[n];
                }
                for(int j = 0; j < pairs; ++j) m_h[size_t(j)] = float(h[2 * j] / total);   // the even taps (the second input of the pair), first half; the second is its mirror
                m_centre = float(h[centre] / total);
            }
            void reset() { m_b.fill(0.0f); m_a.fill(0.0f); m_w = 0; m_ai = 0; }
            // two oversampled samples in, one out
            float process(const float a, const float b)
            {
                m_b[size_t(m_w)] = b; m_b[size_t(m_w + branch)] = b; m_w = (m_w + 1) % branch;
                m_a[size_t(m_ai)] = a; m_ai = (m_ai + 1) % (centre / 2 + 1);   // m_a[m_ai] is now a delayed by 19 pairs (the centre tap, 39 samples back)
                const float* x = &m_b[size_t(m_w)];   // x[branch - 1] newest .. x[0] oldest; tap 2j reads x[branch - 1 - j]
                float acc = m_centre * m_a[size_t(m_ai)];
                for(int j = 0; j < pairs; ++j) acc += m_h[size_t(j)] * (x[branch - 1 - j] + x[j]);
                return acc;
            }
        private:
            std::array<float, 2 * branch> m_b{};
            std::array<float, centre / 2 + 1> m_a{};
            std::array<float, pairs> m_h{};
            float m_centre = 0.0f;
            int m_w = 0, m_ai = 0;
        };

        // One-pole ADSR (analog style: the attack aims above full scale and stops at 1). Times in seconds to about -60 dB.
        struct Adsr
        {
            enum Stage : uint8_t { Idle, Attack, Decay, Release };
            float level = 0.0f;
            Stage stage = Idle;
            float ca = 1.0f, cd = 1.0f, cr = 1.0f, sustain = 0.0f;
            static float coef(const double seconds, const double rate) { return seconds <= 0.0 ? 1.0f : float(1.0 - std::exp(-6.9 / (seconds * rate))); }
            void set(const double a, const double d, const float s, const double r, const double rate) { ca = coef(a / 4.0, rate); cd = coef(d, rate); cr = coef(r, rate); sustain = s; }
            void gate(const bool on) { stage = on ? Attack : (stage == Idle ? Idle : Release); }
            float step()
            {
                switch(stage)
                {
                case Attack: level += (1.3f - level) * ca; if(level >= 1.0f) { level = 1.0f; stage = Decay; } break;
                case Decay: level += (sustain - level) * cd; break;
                case Release: level -= level * cr; break;
                case Idle: break;
                }
                if(stage != Attack && level < 1.0e-6f && (stage == Release || sustain <= 0.0f)) { level = 0.0f; stage = Idle; }
                return level;
            }
        };

        // Everything a note plays with; all plain numbers (the machine adapter maps the knobs onto these).
        struct Params
        {
            float wave = 32.0f / 127.0f;   // 0 triangle, 0.25 saw, 0.5 square, 0.5..0.75 pulse width 50 % -> 10 %, 0.75..1 synced saw (ratio 1 -> 5)
            float detune = 0.0f;           // 0 = one oscillator; > 0 = four, spread up to +-35 cents
            float cutoffHz = 1500.0f;
            float resonance = 0.3f;        // 0..1; self-oscillation from about 0.93
            float envOctaves = 3.0f;       // filter envelope depth, signed
            float drive = 0.15f;           // 0..1: +0 .. +24 dB into the ladder
            float keytrack = 0.5f;         // cutoff follows the note by this share
            float glideSeconds = 0.0f;
            float drift = 1.0f;            // 0 = none, 1 = about 3 cents of slow pitch wander and 0.1 semitone of cutoff wander
            float ampA = 0.001f, ampD = 0.4f, ampS = 0.0f, ampR = 0.3f;
            float fltA = 0.0f, fltD = 0.2f, fltS = 0.0f, fltR = 0.2f;
            float level = 1.0f;            // linear output gain (before the adapter's calibration)
        };

        class Voice
        {
        public:
            bool prepare(const double sampleRate)
            {
                if(!(sampleRate >= 8000.0 && sampleRate <= 192000.0)) return false;
                m_fs = sampleRate;
                m_fs2 = 2.0 * sampleRate;
                m_invFs2 = float(1.0 / m_fs2);
                m_dtBase = float(440.0 / m_fs2);
                reset(0x56413232u);
                m_prepared = true;
                setParams(m_p);
                return true;
            }
            [[nodiscard]] bool prepared() const { return m_prepared; }
            [[nodiscard]] double sampleRate() const { return m_fs; }

            void reset(const uint32_t seed)
            {
                m_rng.s = seed ? seed : 1u;
                for(auto& o : m_osc) o.reset(0.0f);
                m_ladder.reset(); m_dec.reset();
                m_amp.level = 0.0f; m_amp.stage = Adsr::Idle; m_flt.level = 0.0f; m_flt.stage = Adsr::Idle;   // the times stay (setParams owns them)
                m_drift.fill(0.0f); m_cutDrift = 0.0f;
                m_tick = 0; m_note = m_target = 60.0f;
                m_snap = true;
                m_sounding = false;
            }

            void setParams(const Params& p)
            {
                m_p = p;
                if(!m_prepared) return;
                m_amp.set(p.ampA, p.ampD, p.ampS, p.ampR, m_fs2);
                const double tickRate = m_fs2 / controlTick;
                m_flt.set(p.fltA, p.fltD, p.fltS, p.fltR, tickRate);
                // the shape of WAVE
                const float w = std::clamp(p.wave, 0.0f, 1.0f);
                Shape s;
                if(w < 0.25f) { const float u = w / 0.25f; s.tri = 1.0f - u; s.saw = u; s.pulse = 0.0f; }
                else if(w < 0.5f) { const float u = (w - 0.25f) / 0.25f; s.tri = 0.0f; s.saw = 1.0f - u; s.pulse = u; s.width = 0.5f; }
                else if(w < 0.75f) { const float u = (w - 0.5f) / 0.25f; s.tri = 0.0f; s.saw = 0.0f; s.pulse = 1.0f; s.width = 0.5f - 0.4f * u; }
                else { const float u = (w - 0.75f) / 0.25f; s.tri = 0.0f; s.saw = 1.0f; s.pulse = 0.0f; s.syncRatio = 1.0f + 4.0f * u; }
                m_shape = s;
                m_unison = p.detune > 0.0f ? maxUnison : 1;
                const float r = std::clamp(p.resonance, 0.0f, 1.0f);
                m_k = 4.3f * std::pow(r, 1.2f);
                m_spreadCents = m_unison > 1 ? 35.0f * std::pow(std::clamp(p.detune, 0.0f, 1.0f), 1.5f) : 0.0f;
                const float d = 0.35f * std::pow(10.0f, 1.2f * std::clamp(p.drive, 0.0f, 1.0f));
                m_inGain = d * (1.0f + 0.5f * m_k);
                m_outGain = std::pow(0.35f / d, 0.4f) * p.level * (m_unison > 1 ? 0.5f : 1.0f);
                m_glideCoef = p.glideSeconds > 0.0f ? Adsr::coef(p.glideSeconds, tickRate) : 1.0f;
            }
            [[nodiscard]] const Params& params() const { return m_p; }

            // A note (MIDI number, may be fractional). legato: glide from where the pitch is and keep the envelopes running.
            void noteOn(const float note, const bool legato = false)
            {
                m_target = note;
                const bool glide = legato && m_sounding && m_p.glideSeconds > 0.0f;
                if(!glide) m_note = note;
                if(!legato || !m_sounding)
                {
                    if(!m_sounding)
                    {
                        static constexpr float spread[maxUnison] = {0.0f, 0.37f, 0.61f, 0.83f};
                        for(int i = 0; i < maxUnison; ++i) m_osc[size_t(i)].reset(m_unison > 1 ? spread[i] : 0.0f);
                        m_ladder.reset(); m_dec.reset();
                    }
                    m_amp.gate(true); m_flt.gate(true);
                }
                m_sounding = true;
                m_tick = 0;
                m_snap = true;
            }
            void noteOff() { m_amp.gate(false); m_flt.gate(false); }
            void setNote(const float note) { m_target = note; if(m_p.glideSeconds <= 0.0f) m_note = note; }
            [[nodiscard]] bool sounding() const { return m_sounding; }
            [[nodiscard]] float ampLevel() const { return m_amp.level; }

            void render(float* out, const size_t frames)
            {
                if(!m_sounding) { std::fill(out, out + frames, 0.0f); return; }
                for(size_t i = 0; i < frames; ++i)
                {
                    float pair[2];
                    for(float& v : pair)
                    {
                        if(m_tick == 0) control();
                        m_tick = (m_tick + 1) & (controlTick - 1);
                        m_coef.add(m_coefStep);   // the filter coefficients move linearly to this tick's target
                        float sum = 0.0f;
                        for(int u = 0; u < m_unison; ++u) sum += m_osc[size_t(u)].step(m_dt[size_t(u)], m_shape);
                        const float y = m_ladder.processWith(sum * m_inGain, m_coef, m_k);
                        v = y * m_amp.step() * m_outGain;
                    }
                    out[i] = m_dec.process(pair[0], pair[1]);
                }
                if(m_amp.stage == Adsr::Idle) m_sounding = false;
            }

        private:
            // Once per tick (32 oversampled samples). The state runs one tick ahead (advance): the pitch steps to the values computed a tick ago, and the
            // ladder coefficients ramp linearly from where they are to the target for the END of this tick, so they follow the curve instead of
            // lagging it. A note-on starts at its target. No libm: fastExp2 and fastTan.
            void control()
            {
                if(m_snap) { advance(); m_snap = false; m_coef = m_coefTarget; }
                m_dt = m_dtNext;
                advance();
                m_coefStep = LadderCoef::step(m_coef, m_coefTarget, 1.0f / float(controlTick));
            }
            void advance()
            {
                m_note += (m_target - m_note) * m_glideCoef;
                const float driftAmount = std::clamp(m_p.drift, 0.0f, 1.0f);
                static constexpr float offsets[maxUnison] = {-1.0f, 1.0f, -1.0f / 3.0f, 1.0f / 3.0f};
                for(int u = 0; u < m_unison; ++u)
                {
                    float& d = m_drift[size_t(u)];
                    d = d * 0.998f + m_rng.next() * 0.0052f;   // AR(1) per 32 samples (was 0.9995 and 0.0026 per 8): about 0.03 semitone standard deviation, 0.18 s memory
                    const float semis = m_note + (m_unison > 1 ? offsets[u] * m_spreadCents * 0.01f : 0.0f) + driftAmount * d;
                    m_dtNext[size_t(u)] = std::min(m_dtBase * fastExp2((semis - 69.0f) * (1.0f / 12.0f)), 0.25f);
                }
                m_cutDrift = m_cutDrift * 0.998f + m_rng.next() * 0.018f;
                const float env = m_flt.step();
                const float octaves = m_p.envOctaves * env + m_p.keytrack * (m_note - 60.0f) * (1.0f / 12.0f) + driftAmount * m_cutDrift * (1.0f / 12.0f);
                const float fc = std::clamp(m_p.cutoffHz * fastExp2(octaves), 8.0f, 0.45f * float(m_fs2));
                m_coefTarget = LadderCoef::make(Ladder::coefficientFast(fc * m_invFs2), m_k);
            }

            Params m_p;
            Shape m_shape;
            std::array<Osc, maxUnison> m_osc{};
            std::array<float, maxUnison> m_dt{}, m_dtNext{};
            std::array<float, maxUnison> m_drift{};
            Ladder m_ladder;
            Decimator m_dec;
            Adsr m_amp, m_flt;
            Rng m_rng;
            double m_fs = 44100.0, m_fs2 = 88200.0;
            float m_note = 60.0f, m_target = 60.0f, m_glideCoef = 1.0f, m_cutDrift = 0.0f;
            LadderCoef m_coef, m_coefStep, m_coefTarget;
            float m_k = 0.0f, m_inGain = 1.0f, m_outGain = 1.0f, m_spreadCents = 0.0f, m_invFs2 = 1.0f / 88200.0f, m_dtBase = 440.0f / 88200.0f;
            int m_unison = 1, m_tick = 0;
            bool m_sounding = false, m_prepared = false, m_snap = true;
        };
    }

    // The machine: eight positional knobs (engine words = 128 * knob) PTCH WAVE DETN CUT RES ENV DEC DRIV, the pool's pitch ratio, 32-frame blocks.
    class Va2Candidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;
        // The output calibration: a default hit peaks near -24 dBFS at the main output of a bare session (the internal level, fnaMachineKitTest).
        static constexpr float outputCalibration = 1.227f;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        // C4, a saw, one oscillator, a half-open filter with some resonance, three octaves of filter envelope, a 0.4 s decay, a little drive.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 32, 0, 64, 40, 96, 60, 20}; }
        static Raw defaultControls() { Raw raw; fromKnobs(defaultKnobs(), raw); return raw; }

        // The knob laws (docs/machines/va-2.review.md, parameter matrix). k = knob 0..127 (fractional for a word between steps).
        static double noteOf(const double k) { return 12.0 + 0.75 * k; }                                     // C0 .. 107.25
        static double cutoffOf(const double k) { return 20.0 * std::exp2(10.0 * k / 127.0); }                // 20 Hz .. 20.5 kHz
        static double decayOf(const double k) { return 0.02 * std::exp2(9.0 * k / 127.0); }                 // 20 ms .. 10.2 s; 127 holds
        static va2::Params paramsOf(const Raw& raw)
        {
            const auto k = [&](const size_t i) { return double(raw.words[i]) / 128.0; };
            va2::Params p;
            p.wave = float(k(1) / 127.0);
            p.detune = float(k(2) / 127.0);
            p.cutoffHz = float(cutoffOf(k(3)));
            p.resonance = float(k(4) / 127.0);
            p.envOctaves = float((k(5) - 64.0) / 63.0 * 6.0);
            const bool hold = k(6) >= 126.5;
            const double dec = decayOf(k(6));
            p.ampA = 0.001f; p.ampD = float(dec); p.ampS = hold ? 1.0f : 0.0f; p.ampR = float(dec);
            p.fltA = 0.0f; p.fltD = float(0.5 * dec); p.fltS = 0.0f; p.fltR = float(0.5 * dec);
            p.drive = float(k(7) / 127.0);
            p.keytrack = 0.5f;
            p.glideSeconds = 0.0f;
            p.drift = 1.0f;
            p.level = outputCalibration;
            return p;
        }

        Va2Candidate() = default;
        bool prepare(const double sampleRate)
        {
            if(!m_voice.prepare(sampleRate)) return false;
            m_controls = defaultControls();
            m_voice.setParams(paramsOf(m_controls));
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Machine change: the voice restarts from silence with its fixed seed (deterministic).
        void init() { m_voice.reset(0x56413232u); m_velocity = 1.0f; }

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            if(!(raw == m_controls)) { m_controls = raw; m_voice.setParams(paramsOf(raw)); }
            m_semitones = pitchRatio == 1.0 ? 0.0 : 12.0 * std::log2(pitchRatio);
            m_voice.setNote(float(noteOf(double(raw.words[0]) / 128.0) + m_semitones));
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        void trigger(const float velocity)
        {
            if(!m_prepared) return;
            m_velocity = std::clamp(velocity, 0.0f, 1.0f);
            m_voice.noteOn(float(noteOf(double(m_controls.words[0]) / 128.0) + m_semitones), false);
        }
        void release() { m_voice.noteOff(); }

        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            m_voice.render(out.data(), blockLength);
            if(m_velocity != 1.0f) for(auto& v : out) v *= m_velocity;
            return true;
        }
        // The Monomachine chain source interface (fnaMiMmVoice.h): 16 frames, silent when idle.
        static constexpr size_t chainFrames = 16;
        bool renderChainBlock(float* out16)
        {
            if(!m_prepared) { std::fill(out16, out16 + chainFrames, 0.0f); return false; }
            m_voice.render(out16, chainFrames);
            if(m_velocity != 1.0f) for(size_t i = 0; i < chainFrames; ++i) out16[i] *= m_velocity;
            return true;
        }
        [[nodiscard]] bool sounding() const { return m_voice.sounding(); }
        [[nodiscard]] const va2::Voice& voice() const { return m_voice; }

    private:
        va2::Voice m_voice;
        Raw m_controls = defaultControls();
        double m_semitones = 0.0;
        float m_velocity = 1.0f;
        bool m_prepared = false;
    };
}
