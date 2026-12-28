#pragma once
// The front of the master chain (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, milestone M7): slot 1 Volume, slot 2 Foundation, slot 3 Tone, between the
// Console7 decode of Main and the recovered master front (LiveMaster). Each slot is a ProcessorSlot (bypass crossfade, model swap).
//   Volume      one gain, -12..+12 dB, 5 ms glide (linear gain across each block).
//   Foundation  a first-order tilt around 650 Hz: a low shelf of +t/2 dB and a high shelf of -t/2 dB (so t is the end-to-end tilt), -3..+3.
//   Tone        our own tone (Baxandall2 port: Bass, Treble, +/-4 dB, and two RBJ bells, Mid 1 kHz Q 0.7 +/-6 dB, Presence 4.5 kHz Q 1.0 +/-4 dB). It is not the
//               recovered MD EQ: that is its own master option (masterMdEqOn), inside LiveMaster behind the int24 adapter, as is the recovered Dynamix (masterDynOn).
//               Gain staging order: Main -> these front slots (neutral by default) -> MD EQ -> Dynamix -> our comp -> Stereo -> De-esser -> DA + ANALOG -> limiter.
// Parameters move through a one-pole glide at block rate (5 ms); coefficients are recomputed per block only while a value moves. process()
// takes no lock, allocates nothing and calls no libm per sample. A non-finite state or output zeroes the block, resets and counts.
#include "fnaAwBaxandall2.h"
#include "fnaAwToTape9.h"
#include "fnaMixProcessor.h"

#include "fnaMixBusComp.h"
#include "fnaMixDeEsser.h"
#include "fnaMixStereo.h"

#include <array>
#include <utility>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindVolume = 6, kindFoundation = 7, kindTone = 8;
        enum VolumeParam : uint16_t { volGain = 0 };
        enum FoundationParam : uint16_t { fndTilt = 0 };
        enum ToneParam : uint16_t { toneBass = 0, toneMid = 1, toneTreble = 2, tonePresence = 3 };
        inline constexpr std::array<ParamSpec, 1> volumeParams{{{volGain, "volume", -12, 12, 0, 5.0f, ParamSpec::Db}}};
        inline constexpr std::array<ParamSpec, 1> foundationParams{{{fndTilt, "tilt", -3, 3, 0, 5.0f, ParamSpec::Db}}};
        inline constexpr std::array<ParamSpec, 4> toneParams{{
            {toneBass, "bass", -4, 4, 0, 5.0f, ParamSpec::Db},
            {toneMid, "mid", -6, 6, 0, 5.0f, ParamSpec::Db},
            {toneTreble, "treble", -4, 4, 0, 5.0f, ParamSpec::Db},
            {tonePresence, "presence", -4, 4, 0, 5.0f, ParamSpec::Db},
        }};

        class VolumeProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override { m_rate = rate; reset(); return true; }
            void reset() override { m_db.cur = m_db.target; m_gain = float(std::pow(10.0, m_db.cur / 20.0)); }
            void setParam(const uint16_t id, const float value) override
            { if(id == volGain && std::isfinite(value)) m_db.target = std::clamp(double(value), -12.0, 12.0); }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_db.settledAtZero() && m_gain == 1.0f) return;
                m_db.step(glideCoefficient(m_rate, n));
                const float next = float(std::pow(10.0, m_db.cur / 20.0));
                const float d = (next - m_gain) / float(n);
                float g = m_gain;
                for(uint32_t i = 0; i < n; ++i) { g += d; l[i] *= g; r[i] *= g; }
                m_gain = next;
            }
            [[nodiscard]] bool tailActive() const override { return false; }
            [[nodiscard]] bool neutral() const override { return m_db.settledAtZero() && m_gain == 1.0f; }
        private:
            double m_rate = 44100.0;
            Glide m_db;
            float m_gain = 1.0f;
        };

        // One first-order section, transposed direct form II, double state.
        struct OnePole
        {
            double b0 = 1, b1 = 0, a1 = 0, s[2]{};
            void reset() { s[0] = s[1] = 0.0; }
            double run(const int ch, const double x) { const double y = b0 * x + s[ch]; s[ch] = b1 * x - a1 * y; return y; }
        };

        class FoundationProcessor final : public MixProcessor
        {
        public:
            static constexpr double pivotHz = 650.0;
            bool prepare(const double rate, uint32_t) override { m_rate = rate; reset(); return true; }
            void reset() override { m_low.reset(); m_high.reset(); m_tilt.cur = m_tilt.target; design(); }
            void setParam(const uint16_t id, const float value) override
            { if(id == fndTilt && std::isfinite(value)) m_tilt.target = std::clamp(double(value), -3.0, 3.0); }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_tilt.settledAtZero()) return;
                if(m_tilt.step(glideCoefficient(m_rate, n))) design();
                for(uint32_t i = 0; i < n; ++i)
                {
                    l[i] = float(m_high.run(0, m_low.run(0, double(l[i]))));
                    r[i] = float(m_high.run(1, m_low.run(1, double(r[i]))));
                }
                for(auto* section : {&m_low, &m_high}) for(auto& v : section->s) if(std::fabs(v) < 1e-30) v = 0.0;
                if(m_tilt.settledAtZero()) { m_low.reset(); m_high.reset(); }
            }
            [[nodiscard]] bool finite() const { return std::isfinite(m_low.s[0] + m_low.s[1] + m_high.s[0] + m_high.s[1]); }
            [[nodiscard]] bool tailActive() const override { return !m_tilt.settledAtZero(); }
            [[nodiscard]] bool neutral() const override { return m_tilt.settledAtZero(); }
        private:
            // Analog prototypes through the bilinear transform. Low shelf (s + wz) / (s + wp), gain G at DC, 1 above, centred on the pivot
            // (wz = wc sqrt(G), wp = wc / sqrt(G)); high shelf G (s + wz) / (s + wp), 1 at DC, G above (wz = wc / sqrt(G), wp = wc sqrt(G)).
            void design()
            {
                const double wc = 2.0 * 3.14159265358979323846 * pivotHz, k = 2.0 * m_rate;
                const double gl = std::pow(10.0, (m_tilt.cur * 0.5) / 20.0), gh = 1.0 / gl, sl = std::sqrt(gl), sh = std::sqrt(gh);
                {
                    const double wz = wc * sl, wp = wc / sl, inv = 1.0 / (k + wp);
                    m_low.b0 = (k + wz) * inv; m_low.b1 = (wz - k) * inv; m_low.a1 = (wp - k) * inv;
                }
                {
                    const double wz = wc / sh, wp = wc * sh, inv = 1.0 / (k + wp);
                    m_high.b0 = gh * (k + wz) * inv; m_high.b1 = gh * (wz - k) * inv; m_high.a1 = (wp - k) * inv;
                }
            }
            double m_rate = 44100.0;
            Glide m_tilt;
            OnePole m_low, m_high;
        };

        // RBJ peaking bell, transposed direct form II, double state.
        struct Bell
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, s1[2]{}, s2[2]{};
            void reset() { s1[0] = s1[1] = s2[0] = s2[1] = 0.0; }
            void design(const double rate, const double hz, const double q, const double db)
            {
                const double A = std::pow(10.0, db / 40.0), w = 2.0 * 3.14159265358979323846 * hz / rate;
                const double alpha = std::sin(w) / (2.0 * q), c = std::cos(w), inv = 1.0 / (1.0 + alpha / A);
                b0 = (1.0 + alpha * A) * inv; b1 = -2.0 * c * inv; b2 = (1.0 - alpha * A) * inv; a1 = -2.0 * c * inv; a2 = (1.0 - alpha / A) * inv;
            }
            double run(const int ch, const double x)
            {
                const double y = b0 * x + s1[ch];
                s1[ch] = b1 * x - a1 * y + s2[ch];
                s2[ch] = b2 * x - a2 * y;
                return y;
            }
            void flush() { for(auto* v : {&s1[0], &s1[1], &s2[0], &s2[1]}) if(std::fabs(*v) < 1e-30) *v = 0.0; }
            [[nodiscard]] bool finite() const { return std::isfinite(s1[0] + s1[1] + s2[0] + s2[1]); }
        };

        class ToneProcessor final : public MixProcessor
        {
        public:
            static constexpr double midHz = 1000.0, midQ = 0.7, presenceHz = 4500.0, presenceQ = 1.0;
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_core.prepare(rate);
                reset();
                m_ramp = uint32_t(std::max(1.0, std::ceil(rate * 0.005)));
                return true;
            }
            void reset() override
            {
                m_core.reset();
                m_mid.reset(); m_pres.reset();
                for(auto& g : m_g) g.cur = g.target;
                m_act = allTargetsZero() ? 0.0f : 1.0f;
                m_coreAct = (m_g[toneBass].target != 0.0 || m_g[toneTreble].target != 0.0) ? 1.0f : 0.0f;
                design(true);
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= m_g.size() || !std::isfinite(value)) return;
                const auto& spec = toneParams[id];
                m_g[id].target = std::clamp(double(value), double(spec.min), double(spec.max));
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const float actTarget = allTargetsZero() ? 0.0f : 1.0f;
                if(actTarget == 0.0f && m_act == 0.0f) { for(auto& g : m_g) g.cur = 0.0; m_coreAct = 0.0f; return; }
                const double a = glideCoefficient(m_rate, n);
                bool moved = false;
                for(auto& g : m_g) moved = g.step(a) || moved;
                if(m_act == 0.0f) { m_core.reset(); m_mid.reset(); m_pres.reset(); moved = true; }   // waking: cold state, designed for the current gains
                if(moved) design(false);
                const bool blending = m_act != actTarget;
                if(!blending)
                {
                    run(l, r, n);
                }
                else
                {
                    // dry/processed blend over the activation ramp, so leaving or entering the neutral setting is not a step
                    std::array<float, 2 * 256> dry;
                    for(uint32_t base = 0; base < n; base += 256)
                    {
                        const uint32_t c = std::min<uint32_t>(256, n - base);
                        std::copy(l + base, l + base + c, dry.begin()); std::copy(r + base, r + base + c, dry.begin() + 256);
                        run(l + base, r + base, c);
                        for(uint32_t i = 0; i < c; ++i)
                        {
                            if(m_act != actTarget) m_act = actTarget > m_act ? std::min(actTarget, m_act + 1.0f / float(m_ramp)) : std::max(actTarget, m_act - 1.0f / float(m_ramp));
                            l[base + i] = dry[i] + (l[base + i] - dry[i]) * m_act;
                            r[base + i] = dry[256 + i] + (r[base + i] - dry[256 + i]) * m_act;
                        }
                    }
                }
                m_core.flush(); m_mid.flush(); m_pres.flush();
                if(!(m_core.finite() && m_mid.finite() && m_pres.finite())) { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); reset(); ++m_faults; }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            [[nodiscard]] bool neutral() const override { return allTargetsZero() && m_act == 0.0f; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }
        private:
            // The Baxandall2 pair is not exactly flat at 0 dB (the flip interleave of the original leaves up to about 0.8 dB of ripple), so a
            // Mid or Presence move with Bass and Treble at 0 must not run it: it blends in over 5 ms when either of them leaves 0.
            void run(float* l, float* r, const uint32_t n)
            {
                const float coreTarget = (m_g[toneBass].target != 0.0 || m_g[toneTreble].target != 0.0) ? 1.0f : 0.0f;
                if(coreTarget == 0.0f && m_coreAct == 0.0f) m_core.reset();
                else if(m_coreAct == coreTarget) m_core.process(l, r, n);
                else
                {
                    std::array<float, 2 * 256> dry;
                    for(uint32_t base = 0; base < n; base += 256)
                    {
                        const uint32_t c = std::min<uint32_t>(256, n - base);
                        std::copy(l + base, l + base + c, dry.begin()); std::copy(r + base, r + base + c, dry.begin() + 256);
                        m_core.process(l + base, r + base, c);
                        for(uint32_t i = 0; i < c; ++i)
                        {
                            if(m_coreAct != coreTarget) m_coreAct = coreTarget > m_coreAct ? std::min(coreTarget, m_coreAct + 1.0f / float(m_ramp)) : std::max(coreTarget, m_coreAct - 1.0f / float(m_ramp));
                            l[base + i] = dry[i] + (l[base + i] - dry[i]) * m_coreAct;
                            r[base + i] = dry[256 + i] + (r[base + i] - dry[256 + i]) * m_coreAct;
                        }
                    }
                }
                if(m_midOn) for(uint32_t i = 0; i < n; ++i) { l[i] = float(m_mid.run(0, double(l[i]))); r[i] = float(m_mid.run(1, double(r[i]))); }
                if(m_presOn) for(uint32_t i = 0; i < n; ++i) { l[i] = float(m_pres.run(0, double(l[i]))); r[i] = float(m_pres.run(1, double(r[i]))); }
            }
            void design(const bool all)
            {
                (void)all;
                m_core.setGains(m_g[toneTreble].cur, m_g[toneBass].cur);
                m_midOn = std::fabs(m_g[toneMid].cur) > 1e-4;
                m_presOn = std::fabs(m_g[tonePresence].cur) > 1e-4;
                if(m_midOn) m_mid.design(m_rate, midHz, midQ, m_g[toneMid].cur); else m_mid.reset();
                if(m_presOn) m_pres.design(m_rate, presenceHz, presenceQ, m_g[tonePresence].cur); else m_pres.reset();
            }
            [[nodiscard]] bool allTargetsZero() const { for(const auto& g : m_g) if(g.target != 0.0) return false; return true; }

            double m_rate = 44100.0;
            std::array<Glide, 4> m_g{};
            Baxandall2Core m_core;
            Bell m_mid, m_pres;
            bool m_midOn = false, m_presOn = false;
            float m_act = 0.0f, m_coreAct = 0.0f;
            uint32_t m_ramp = 221, m_faults = 0;
        };

        // Slot 4, Resonance (M8): two static notches, Low and High, each an RBJ peaking cut of 0..-6 dB at an ISO centre (Low 125 / 160 / 250 /
        // 315 Hz, High 2.5 / 3.15 / 5 / 6.3 kHz), Q Steep 4 or Wide 1.4. Listen swaps the output for the chosen notch's own constant-0-dB
        // band-pass (same centre, same Q) over a 5 ms crossfade, so the band that would be cut can be found by ear. Frequency, Q and cut
        // glide (5 ms); both cuts at 0 dB with Listen off is an exact pass-through and costs nothing.
        inline constexpr uint16_t kindResonance = 9;
        enum ResParam : uint16_t { resLowFreq = 0, resLowCut = 1, resHighFreq = 2, resHighCut = 3, resQ = 4, resListen = 5 };
        inline constexpr std::array<ParamSpec, 6> resonanceParams{{
            {resLowFreq, "low-freq", 0, 3, 0, 5.0f, ParamSpec::Step},
            {resLowCut, "low-cut", -6, 0, 0, 5.0f, ParamSpec::Db},
            {resHighFreq, "high-freq", 0, 3, 2, 5.0f, ParamSpec::Step},
            {resHighCut, "high-cut", -6, 0, 0, 5.0f, ParamSpec::Db},
            {resQ, "q", 0, 1, 0, 5.0f, ParamSpec::Step},          // 0 Steep (Q 4), 1 Wide (Q 1.4)
            {resListen, "listen", 0, 2, 0, 5.0f, ParamSpec::Step},   // 0 off, 1 Low band, 2 High band
        }};
        inline constexpr std::array<double, 4> resLowHz{125.0, 160.0, 250.0, 315.0};
        inline constexpr std::array<double, 4> resHighHz{2500.0, 3150.0, 5000.0, 6300.0};
        inline constexpr double resQSteep = 4.0, resQWide = 1.4;

        // RBJ band-pass with a constant 0 dB peak gain, transposed direct form II, double state.
        struct BandPass
        {
            double b0 = 0, b2 = 0, a1 = 0, a2 = 0, s1[2]{}, s2[2]{};
            void reset() { s1[0] = s1[1] = s2[0] = s2[1] = 0.0; }
            void design(const double rate, const double hz, const double q)
            {
                const double w = 2.0 * 3.14159265358979323846 * hz / rate, alpha = std::sin(w) / (2.0 * q), c = std::cos(w), inv = 1.0 / (1.0 + alpha);
                b0 = alpha * inv; b2 = -alpha * inv; a1 = -2.0 * c * inv; a2 = (1.0 - alpha) * inv;
            }
            double run(const int ch, const double x)
            {
                const double y = b0 * x + s1[ch];
                s1[ch] = -a1 * y + s2[ch];
                s2[ch] = b2 * x - a2 * y;
                return y;
            }
            void flush() { for(auto* v : {&s1[0], &s1[1], &s2[0], &s2[1]}) if(std::fabs(*v) < 1e-30) *v = 0.0; }
            [[nodiscard]] bool finite() const { return std::isfinite(s1[0] + s1[1] + s2[0] + s2[1]); }
        };

        class ResonanceProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_ramp = uint32_t(std::max(1.0, std::ceil(rate * 0.005)));
                reset();
                return true;
            }
            void reset() override
            {
                m_low.reset(); m_high.reset(); m_bpLow.reset(); m_bpHigh.reset();
                for(auto* g : {&m_lowCut, &m_highCut, &m_lowLog, &m_highLog, &m_q}) g->cur = g->target;
                m_lm = m_listenLow ? 1.0f : 0.0f; m_hm = m_listenHigh ? 1.0f : 0.0f;
                design();
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                case resLowFreq: m_lowLog.target = std::log2(resLowHz[idx(value)]); break;
                case resHighFreq: m_highLog.target = std::log2(resHighHz[idx(value)]); break;
                case resLowCut: m_lowCut.target = std::clamp(double(value), -6.0, 0.0); break;
                case resHighCut: m_highCut.target = std::clamp(double(value), -6.0, 0.0); break;
                case resQ: m_q.target = std::log2(value >= 0.5f ? resQWide : resQSteep); break;
                case resListen: m_listenLow = value > 0.5f && value < 1.5f; m_listenHigh = value >= 1.5f; break;
                default: break;
                }
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const bool listening = m_listenLow || m_listenHigh || m_lm != 0.0f || m_hm != 0.0f;
                if(!listening && neutralCuts()) { m_low.reset(); m_high.reset(); return; }
                const double a = glideCoefficient(m_rate, n);
                bool moved = false;
                for(auto* g : {&m_lowCut, &m_highCut, &m_lowLog, &m_highLog, &m_q}) moved = g->step(a) || moved;
                if(moved) design();
                const float lmT = m_listenLow ? 1.0f : 0.0f, hmT = m_listenHigh ? 1.0f : 0.0f;
                if(lmT != 0.0f && m_lm == 0.0f) m_bpLow.reset();   // a band-pass wakes with cold state
                if(hmT != 0.0f && m_hm == 0.0f) m_bpHigh.reset();
                const float step = 1.0f / float(m_ramp);
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double xl = double(l[i]), xr = double(r[i]);
                    double yl = xl, yr = xr;
                    if(m_lowOn) { yl = m_low.run(0, yl); yr = m_low.run(1, yr); }
                    if(m_highOn) { yl = m_high.run(0, yl); yr = m_high.run(1, yr); }
                    if(m_lm != lmT) m_lm = lmT > m_lm ? std::min(lmT, m_lm + step) : std::max(lmT, m_lm - step);
                    if(m_hm != hmT) m_hm = hmT > m_hm ? std::min(hmT, m_hm + step) : std::max(hmT, m_hm - step);
                    if(m_lm != 0.0f || m_hm != 0.0f)
                    {
                        const double wl = double(m_lm), wh = double(m_hm), dry = 1.0 - wl - wh;
                        const double pl = wl != 0.0 ? m_bpLow.run(0, xl) : 0.0, pr = wl != 0.0 ? m_bpLow.run(1, xr) : 0.0;
                        const double ql = wh != 0.0 ? m_bpHigh.run(0, xl) : 0.0, qr = wh != 0.0 ? m_bpHigh.run(1, xr) : 0.0;
                        yl = yl * dry + pl * wl + ql * wh; yr = yr * dry + pr * wl + qr * wh;
                    }
                    l[i] = float(yl); r[i] = float(yr);
                }
                m_low.flush(); m_high.flush(); m_bpLow.flush(); m_bpHigh.flush();
                if(!(m_low.finite() && m_high.finite() && m_bpLow.finite() && m_bpHigh.finite()))
                { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); reset(); ++m_faults; }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            [[nodiscard]] bool neutral() const override { return neutralCuts() && !m_listenLow && !m_listenHigh && m_lm == 0.0f && m_hm == 0.0f; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }
        private:
            static size_t idx(const float v) { return size_t(std::clamp(int(std::lround(v)), 0, 3)); }
            [[nodiscard]] bool neutralCuts() const { return m_lowCut.settledAtZero() && m_highCut.settledAtZero(); }
            void design()
            {
                const double q = std::exp2(m_q.cur);
                m_lowOn = m_lowCut.cur != 0.0;
                m_highOn = m_highCut.cur != 0.0;
                if(m_lowOn) m_low.design(m_rate, std::exp2(m_lowLog.cur), q, m_lowCut.cur); else m_low.reset();
                if(m_highOn) m_high.design(m_rate, std::exp2(m_highLog.cur), q, m_highCut.cur); else m_high.reset();
                m_bpLow.design(m_rate, std::exp2(m_lowLog.cur), q);
                m_bpHigh.design(m_rate, std::exp2(m_highLog.cur), q);
            }
            double m_rate = 44100.0;
            Glide m_lowCut, m_highCut, m_lowLog{std::log2(resLowHz[0]), std::log2(resLowHz[0])}, m_highLog{std::log2(resHighHz[2]), std::log2(resHighHz[2])},
                  m_q{std::log2(resQSteep), std::log2(resQSteep)};
            Bell m_low, m_high;
            BandPass m_bpLow, m_bpHigh;
            bool m_lowOn = false, m_highOn = false, m_listenLow = false, m_listenHigh = false;
            float m_lm = 0.0f, m_hm = 0.0f;
            uint32_t m_ramp = 221, m_faults = 0;
        };

        // Slot 5, THD (M9), model `harmonic`: an own polynomial shaper, y = x + a2 x^2 + a3 x^3. A sine of amplitude A gains a 2nd harmonic of
        // a2 A / 2 and a 3rd of a3 A^2 / 4 (so the 2nd grows with level, the 3rd with its square, as on a real stage). The amount sets the 2nd
        // harmonic at the -18 dBFS reference from -80 dB (0 %) to -30 dB (100 %); the 3rd is fixed 6 dB under it (even-leaning blend). The
        // fundamental is level-matched at the reference (a fixed divisor 1 + 3/4 a3 A^2), the 2nd's DC is removed by a 10 Hz high-pass on the
        // added term only, and the input is limited to +/-1 before shaping so a hot sum cannot run the cubic away. Order 3 keeps the 3rd
        // harmonic of any tone up to fs/6 (7.3 kHz at 44.1 kHz) below Nyquist; the alias gate in fnaMasterChainTest measures a 5 kHz sine.
        // 0 % is an exact bypass.
        inline constexpr uint16_t kindThd = 10;
        enum ThdParam : uint16_t { thdAmount = 0 };
        inline constexpr std::array<ParamSpec, 1> thdParams{{ {thdAmount, "amount", 0, 100, 0, 5.0f, ParamSpec::Lin} }};
        inline constexpr double thdRefAmp = 0.12589254117941673;   // -18 dBFS

        class HarmonicProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_hp = 1.0 - std::exp(-2.0 * 3.14159265358979323846 * 10.0 / rate);
                reset();
                return true;
            }
            void reset() override { m_amt.cur = m_amt.target; m_px[0] = m_px[1] = m_py[0] = m_py[1] = 0.0; design(); }
            void setParam(const uint16_t id, const float value) override
            {
                if(id == thdAmount && std::isfinite(value)) m_amt.target = std::clamp(double(value), 0.0, 100.0);
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_amt.settledAtZero()) { m_px[0] = m_px[1] = m_py[0] = m_py[1] = 0.0; return; }
                if(m_amt.step(glideCoefficient(m_rate, n, 5.0))) design();
                const double a2 = m_a2, a3 = m_a3, g = m_g, k = 1.0 - m_hp;   // k: the DC blocker pole
                float* ch[2] = {l, r};
                for(int c = 0; c < 2; ++c)
                {
                    double px = m_px[c], py = m_py[c];
                    for(uint32_t i = 0; i < n; ++i)
                    {
                        const double x = double(ch[c][i]), u = std::clamp(x, -1.0, 1.0);
                        const double add = u * u * (a2 + a3 * u);
                        const double y = add - px + k * py;   // DC blocker on the added term
                        px = add; py = y;
                        ch[c][i] = float((x + y) * g);
                    }
                    m_px[c] = std::fabs(px) < 1e-30 ? 0.0 : px; m_py[c] = std::fabs(py) < 1e-30 ? 0.0 : py;
                    if(!std::isfinite(m_px[c] + m_py[c])) { m_px[c] = m_py[c] = 0.0; std::fill(ch[c], ch[c] + n, 0.0f); ++m_faults; }
                }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            [[nodiscard]] bool neutral() const override { return m_amt.settledAtZero(); }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }
        private:
            void design()
            {
                if(m_amt.cur <= 0.0) { m_a2 = m_a3 = 0.0; m_g = 1.0; return; }
                const double h2 = std::pow(10.0, (-80.0 + 50.0 * m_amt.cur / 100.0) / 20.0), h3 = h2 * 0.5;
                m_a2 = 2.0 * h2 / thdRefAmp; m_a3 = 4.0 * h3 / (thdRefAmp * thdRefAmp);
                m_g = 1.0 / (1.0 + 0.75 * m_a3 * thdRefAmp * thdRefAmp);
            }
            double m_rate = 44100.0, m_hp = 0.0014, m_a2 = 0, m_a3 = 0, m_g = 1.0, m_px[2]{}, m_py[2]{};
            Glide m_amt;
            uint32_t m_faults = 0;
        };

        // Slot 5, THD, model `tape` (M19): the ToTape9 port (fnaAwToTape9.h). The one Amount knob (0..100 %) drives the tape: input drive 0 to +12 dB
        // into TapeHack (the odd sine series), flutter depth 0.2 to 0.5 of upstream's knob, head bump 0 to upstream's default, with Dubly, hysteresis,
        // the slew-steered averaging and ClipOnly3 at upstream's defaults. The output gain level-matches a -18 dBFS tone through the static curve, so
        // the amount changes colour and not loudness. Tape is never neutral (its ceiling and 1-sample delay are part of it); the slot switch is the
        // off. The delay (ClipOnly3's one 44.1 kHz-sample hold plus the averaging, under 50 us) is the model's own and is not counted as latency.
        class TapeProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_core.prepare(rate);
                reset();
                return true;
            }
            void reset() override { m_amt.cur = m_amt.target; m_core.reset(); design(); }
            void setParam(const uint16_t id, const float value) override
            {
                if(id == thdAmount && std::isfinite(value)) m_amt.target = std::clamp(double(value), 0.0, 100.0);
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_amt.step(glideCoefficient(m_rate, n, 5.0))) design();
                if(!m_core.process(l, r, n)) ++m_faults;
            }
            [[nodiscard]] bool tailActive() const override { return true; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }
        private:
            // The static TapeHack curve, for the level match only.
            static double hack(double v)
            {
                v = std::clamp(v, -2.305929007734908, 2.305929007734908);
                const double v2 = v * v;
                double e = v * v2, y = v - e / 6.0;
                e *= v2; y += e / 69.0;
                e *= v2; y -= e / 2530.08;
                e *= v2; y += e / 224985.6;
                e *= v2; y -= e / 9979200.0;
                return y;
            }
            void design()
            {
                const double a = m_amt.cur / 100.0, gain = std::pow(10.0, 12.0 * a / 20.0);
                ToTape9Core::Knobs k;
                k.a = 0.5 * std::pow(10.0, 0.3 * a);       // input gain = (2 A)^2 = gain
                k.d = 0.2 + 0.3 * a;
                k.g = 0.5 * a;
                k.i = 0.5 * thdRefAmp / hack(gain * thdRefAmp);   // output gain 2 I levels a -18 dBFS tone back
                m_core.setKnobs(k);
            }
            double m_rate = 44100.0;
            ToTape9Core m_core;
            Glide m_amt;
            uint32_t m_faults = 0;
        };

        // Parameter ids of the C ABI / worklet command (fna_mixer_master): the slot switches, the Tone model and the knobs.
        enum MasterId : uint32_t { masterVolOn = 0, masterVolGain = 1, masterFndOn = 2, masterFndTilt = 3, masterToneOn = 4, masterMdEqOn = 5,
                                   masterBass = 6, masterMid = 7, masterTreble = 8, masterPresence = 9,
                                   masterResOn = 10, masterResLowFreq = 11, masterResLowCut = 12, masterResHighFreq = 13, masterResHighCut = 14, masterResQ = 15, masterResListen = 16,
                                   masterThdOn = 17, masterThdAmount = 18, masterThdModel = 19,
                                   // M10 Comp (held here, applied to the comp stage in LiveMaster by the session): on (our comp), Dynamix on (the recovered Dynamix, its own stage in front of the comp), character 1..4, Mix %,
                                   // link, variance, threshold dB, ratio 2/4/10, attack ms, release code, make-up dB, detector high-pass code (fnaMixBusComp.h)
                                   masterCmpOn = 20, masterDynOn = 21, masterCmpChar = 22, masterCmpMix = 23, masterCmpLink = 24, masterCmpVariance = 25,
                                   masterCmpThresh = 26, masterCmpRatio = 27, masterCmpAttack = 28, masterCmpRelease = 29, masterCmpMakeup = 30, masterCmpHpf = 31,
                                   // M11 Stereo (after the comp): on, Mono below Hz (0 off, 40..250), Enhance %
                                   masterStereoOn = 32, masterStereoMono = 33, masterStereoEnhance = 34,
                                   // M12 De-esser (after Stereo, before the limiter): on, De-ess %, Freq Hz (3000..10000)
                                   masterDesOn = 35, masterDesAmount = 36, masterDesFreq = 37,
                                   // M13 (held here, applied by the session at the host rate): limiter ceiling in dBTP (-12..0, default -1), Turbo (0/1), Output Trim in dB (-12..0)
                                   masterLimCeil = 38, masterLimTurbo = 39, masterTrim = 40,
                                   // M33 Listen mode of the master (0 off, 1 Sub, 2 Highs, 3 Peaks, 4 Side, 5 Mono, 6 Mid): monitor only, the last stage of the live output, never saved (fnaMixMonitor.h)
                                   masterMonitor = 41,
                                   // M34 De-esser model (0 Classic split band, 1 Smooth: DeBess port); De-ess and Freq go to both models
                                   masterDesModel = 42,
                                   masterIdCount = 43 };

        class MasterFront
        {
        public:
            static constexpr uint32_t block = 32;
            bool prepare(const double rate)
            {
                if(rate <= 0) return false;
                m_volume = ProcessorSlot{}; m_foundation = ProcessorSlot{}; m_tone = ProcessorSlot{}; m_res = ProcessorSlot{}; m_thd = ProcessorSlot{}; m_stereo = ProcessorSlot{}; m_des = ProcessorSlot{}; m_slotFaultsSeen = 0;
                if(!m_volume.prepare(rate, block, 0) || !m_foundation.prepare(rate, block, 0) || !m_tone.prepare(rate, block, 0) || !m_res.prepare(rate, block, 0) || !m_thd.prepare(rate, block, 0) || !m_stereo.prepare(rate, block, 0) || !m_des.prepare(rate, block, 0)) return false;
                if(m_volume.addModel(std::make_unique<VolumeProcessor>()) == ProcessorSlot::npos) return false;
                if(m_foundation.addModel(std::make_unique<FoundationProcessor>()) == ProcessorSlot::npos) return false;
                if(m_tone.addModel(std::make_unique<ToneProcessor>()) == ProcessorSlot::npos) return false;    // model 0: our own tone (the recovered MD EQ is its own option, mdEqOn)
                if(m_res.addModel(std::make_unique<ResonanceProcessor>()) == ProcessorSlot::npos) return false;
                if(m_thd.addModel(std::make_unique<HarmonicProcessor>()) == ProcessorSlot::npos) return false;   // model 0: harmonic
                if(m_thd.addModel(std::make_unique<TapeProcessor>()) == ProcessorSlot::npos) return false;      // model 1: tape (M19)
                if(m_stereo.addModel(std::make_unique<StereoProcessor>()) == ProcessorSlot::npos) return false;
                if(m_des.addModel(std::make_unique<DeEsserProcessor>()) == ProcessorSlot::npos) return false;        // model 0: classic split band
                if(m_des.addModel(std::make_unique<SmoothDeEsserProcessor>()) == ProcessorSlot::npos) return false;   // model 1: smooth (M34)
                m_mdEqOn = true;
                m_on = {true, true, true, true, true};
                m_stereoOn = true; m_stereo.setBypass(false); m_des.setBypass(false); m_corr = {}; m_removedLevel = 0.0f;
                m_volume.setBypass(false); m_foundation.setBypass(false); m_tone.setBypass(false); m_res.setBypass(false); m_thd.setBypass(false);
                m_prepared = true;
                m_comp = compDefaults; m_compDirty = true;
                setLegacyImage(m_legacyWidth, m_legacyBassHz);
                for(uint32_t id = 0; id < masterIdCount; ++id) if(m_kept[id].first) set(id, m_kept[id].second);   // settings survive a prepare
                return true;
            }
            // A new stream: drops filter state, keeps the settings.
            void reset()
            {
                for(auto* slot : {&m_volume, &m_foundation, &m_tone, &m_res, &m_thd, &m_stereo, &m_des}) for(size_t i = 0; i < slot->modelCount(); ++i) slot->model(i)->reset();
            }
            // A new PROJECT (reset-project), not a new stream: every setting a project can hold goes back to the constructed state (a prepare keeps them, a project must not: Set A's
            // Stereo "mono below" or Dynamix would otherwise glide into Set B from where A left it, review 2026-10-31 finding 16), then the filter state and every glide snap to it.
            // RT-safe: the processors' own set() calls, no allocation. The defaults are the ParamSpec defaults of the master slots (the page's own default values are sent by the document).
            void resetSettings()
            {
                if(!m_prepared) return;
                static constexpr float defaults[masterIdCount] = {1, 0, 1, 0, 1, 1, 0, 0, 0, 0,   // vol-on .. presence
                    1, 0, 0, 2, 0, 0, 0, 1, 0, 0,                                                   // res-on .. thd-model
                    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                             // the comp ids (m_comp below)
                    1, 0, 0, 1, 0, 6000, 0, 0, 0, 0, 0};                                            // ste-on, mono, enhance, des-on, amount, freq, (host-rate ids: unset below), model
                for(uint32_t id = 0; id < masterIdCount; ++id)
                {
                    if(id >= masterCmpOn && id < masterStereoOn) continue;   // m_comp
                    if(id >= masterLimCeil && id != masterDesModel) continue;   // ceiling, Turbo, Trim, Listen: cleared with the settings below
                    if(m_kept[id].first) set(id, defaults[id]);
                }
                for(auto& kept : m_kept) kept = {false, 0.0f};
                m_comp = compDefaults; m_compDirty = true;
                reset();
            }
            // One value by MasterId. False for an unknown id, a non-finite value or a model outside 0..1.
            bool set(const uint32_t id, const float value)
            {
                if(!m_prepared || !std::isfinite(value) || id >= masterIdCount) return false;
                if((id == masterMdEqOn || id == masterDynOn || id == masterDesModel) && value != 0.0f && value != 1.0f) return false;
                if(id == masterMonitor && (value < 0.0f || value > 6.0f || value != std::floor(value))) return false;
                if((id == masterLimTurbo && value != 0.0f && value != 1.0f) || ((id == masterLimCeil || id == masterTrim) && (value < -12.0f || value > 0.0f))) return false;
                m_kept[id] = {true, value};
                if(id == masterDesModel) return m_des.selectModel(size_t(value));
                if(id >= masterLimCeil) return true;   // host-rate stages: the session reads them back
                if(id >= masterDesOn)
                {
                    if(id == masterDesOn) m_des.setBypass(value == 0.0f);
                    else for(size_t i = 0; i < m_des.modelCount(); ++i) m_des.model(i)->setParam(id == masterDesAmount ? deAmount : deFreq, value);
                    return true;
                }
                if(id >= masterStereoOn)
                {
                    auto* st = m_stereo.model(0);
                    if(id == masterStereoOn) { m_stereoOn = value != 0.0f; m_stereo.setBypass(!m_stereoOn); }
                    else if(id == masterStereoMono) st->setParam(stMonoBelow, value);
                    else st->setParam(stEnhance, value);
                    return true;
                }
                if(id >= masterCmpOn)
                {
                    m_comp[id - masterCmpOn] = value;
                    if(id == masterCmpChar)
                    {   // a character loads its threshold, ratio and attack; the explicit ids sent after it override them
                        const auto c = compCharacters[size_t(std::clamp(std::lround(value), 1l, 4l) - 1)];
                        m_comp[masterCmpThresh - masterCmpOn] = c.thresh; m_comp[masterCmpRatio - masterCmpOn] = c.ratio; m_comp[masterCmpAttack - masterCmpOn] = c.attack;
                    }
                    m_compDirty = true;
                    return true;
                }
                switch(id)
                {
                case masterVolOn: m_on[0] = value != 0.0f; m_volume.setBypass(!m_on[0]); return true;
                case masterVolGain: m_volume.model(0)->setParam(volGain, value); return true;
                case masterFndOn: m_on[1] = value != 0.0f; m_foundation.setBypass(!m_on[1]); return true;
                case masterFndTilt: m_foundation.model(0)->setParam(fndTilt, value); return true;
                case masterToneOn: m_on[2] = value != 0.0f; m_tone.setBypass(!m_on[2]); return true;
                case masterMdEqOn:
                    if(value != 0.0f && value != 1.0f) return false;
                    m_mdEqOn = value != 0.0f;
                    return true;
                case masterBass: case masterMid: case masterTreble: case masterPresence:
                {
                    // MasterId order is bass, mid, treble, presence; ToneParam order is the same
                    m_tone.model(0)->setParam(uint16_t(id - masterBass), value);
                    return true;
                }
                case masterResOn: m_on[3] = value != 0.0f; m_res.setBypass(!m_on[3]); return true;
                case masterResLowFreq: m_res.model(0)->setParam(resLowFreq, value); return true;
                case masterResLowCut: m_res.model(0)->setParam(resLowCut, value); return true;
                case masterResHighFreq: m_res.model(0)->setParam(resHighFreq, value); return true;
                case masterResHighCut: m_res.model(0)->setParam(resHighCut, value); return true;
                case masterResQ: m_res.model(0)->setParam(resQ, value); return true;
                case masterResListen: m_res.model(0)->setParam(resListen, value); return true;
                case masterThdOn: m_on[4] = value != 0.0f; m_thd.setBypass(!m_on[4]); return true;
                case masterThdAmount: m_thd.model(0)->setParam(thdAmount, value); m_thd.model(1)->setParam(thdAmount, value); return true;
                case masterThdModel: return value >= 0.0f && m_thd.selectModel(size_t(std::lround(value)));
                default: return false;
                }
            }
            // The former Width settings from the finish params (fx-width 0..200 %, fx-bass 0 / 80 / 120 / 200 Hz): the Stereo slot takes them as separate inputs,
            // side gain = width / 100 and crossover = max(Mono below, bass Hz), so an old project sounds as before and the Master screen never overwrites them.
            void setLegacyImage(const float widthPercent, const float bassHz)
            {
                m_legacyWidth = widthPercent; m_legacyBassHz = bassHz;
                if(!m_prepared) return;
                m_stereo.model(0)->setParam(stLegacyWidth, widthPercent);
                m_stereo.model(0)->setParam(stLegacyBass, bassHz);
            }
            // M45 Delta listen: which = 0 Volume, 1 Foundation, 2 Tone, 3 Resonance, 4 THD / Tape, 5 Stereo, 6 De-esser; any other value (or a null tap) unplugs every slot.
            void setDeltaTap(DeltaTap* tap, const int which)
            {
                ProcessorSlot* slots[7] = {&m_volume, &m_foundation, &m_tone, &m_res, &m_thd, &m_stereo, &m_des};
                for(auto* slot : slots) slot->setDeltaTap(nullptr);
                if(tap && which >= 0 && which < 7) slots[which]->setDeltaTap(tap);
            }
            // True while the recovered MD EQ (inside LiveMaster) is part of the signal.
            [[nodiscard]] bool mdEqActive() const { return m_mdEqOn; }
            [[nodiscard]] bool slotOn(const uint32_t slot) const { return slot < 5 && m_on[slot]; }
            // The comp values (id order from masterCmpOn) and whether one changed since the last take: the session hands them to LiveMaster at a block edge.
            bool takeCompDirty(std::array<float, compValueCount>& out) { if(!m_compDirty) return false; out = m_comp; m_compDirty = false; return true; }

            // G4: the peak (L and R together) at the output of the last block of each front stage: 0 Volume, 1 Foundation, 2 Tone, 3 Resonance, 4 THD,
            // 5 Stereo, 6 De-esser (the meters of the master column; MeterBank::stageOut maps them into the engine order).
            [[nodiscard]] float stagePeak(const size_t i) const { return i < m_stagePeak.size() ? m_stagePeak[i] : 0.0f; }
            static float peakOf(const float* l, const float* r, const uint32_t n)
            { float p = 0.0f; for(uint32_t i = 0; i < n; ++i) { const float a = std::fabs(l[i]), b = std::fabs(r[i]); if(a > p) p = a; if(b > p) p = b; } return std::isfinite(p) ? p : 0.0f; }
            // In place, n frames. A non-finite output is silence, a reset and a count (the caller adds it to the session health counter).
            void process(float* l, float* r, const uint32_t n)
            {
                if(!m_prepared) return;
                m_volume.process(l, r, n); m_stagePeak[0] = peakOf(l, r, n);
                m_foundation.process(l, r, n); m_stagePeak[1] = peakOf(l, r, n);
                m_tone.process(l, r, n); m_stagePeak[2] = peakOf(l, r, n);
                m_res.process(l, r, n); m_stagePeak[3] = peakOf(l, r, n);
                m_thd.process(l, r, n); m_stagePeak[4] = peakOf(l, r, n);
                if(!static_cast<FoundationProcessor*>(m_foundation.model(0))->finite())
                { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); reset(); ++m_faults; }
            }
            // The Stereo slot after the comp (in place, n frames): Mono below and Enhance, then the correlation and removed-side taps.
            void processImage(float* l, float* r, const uint32_t n)
            {
                if(!m_prepared) return;
                m_stereo.process(l, r, n); m_stagePeak[5] = peakOf(l, r, n);
                // Correlation tap (after Stereo): smoothed sums of LR, LL, RR over about 300 ms (a block is 0.7 ms).
                double lr = 0.0, ll = 0.0, rr = 0.0;
                for(uint32_t i = 0; i < n; ++i) { const double a = l[i], b = r[i]; lr += a * b; ll += a * a; rr += b * b; }
                constexpr double k = 0.0024;
                m_corr[0] += (lr - m_corr[0]) * k; m_corr[1] += (ll - m_corr[1]) * k; m_corr[2] += (rr - m_corr[2]) * k;
                const auto* st = static_cast<StereoProcessor*>(m_stereo.model(0));
                m_removedLevel = m_stereo.tailActive() ? float(std::sqrt(st->removedEnergy() / double(n))) : 0.0f;
                m_des.process(l, r, n);   // De-esser: after every stage that adds HF, before the limiter
                m_stagePeak[6] = peakOf(l, r, n);
                m_desGr = !m_des.tailActive() ? 0.0f : m_des.activeModel() == 1 ? static_cast<SmoothDeEsserProcessor*>(m_des.model(1))->reductionDb() : static_cast<DeEsserProcessor*>(m_des.model(0))->reductionDb();
            }
            // The last value set for an id (the explicit one, not a Character's loaded threshold), or `fallback` when none was.
            [[nodiscard]] float kept(const uint32_t id, const float fallback) const { return id < masterIdCount && m_kept[id].first ? m_kept[id].second : fallback; }
            // M13 settings the session applies after the host resampler: the ceiling in dBTP, Turbo and the Output Trim in dB (kept across a prepare).
            [[nodiscard]] bool limiterCeilSet() const { return m_kept[masterLimCeil].first; }
            [[nodiscard]] double limiterCeilDb() const { return m_kept[masterLimCeil].first ? double(m_kept[masterLimCeil].second) : -1.0; }
            [[nodiscard]] bool limiterTurbo() const { return m_kept[masterLimTurbo].first && m_kept[masterLimTurbo].second != 0.0f; }
            // M33: the wanted Listen mode (0 off), kept across a prepare.
            [[nodiscard]] uint32_t monitorMode() const { return m_kept[masterMonitor].first ? uint32_t(m_kept[masterMonitor].second) : 0u; }
            [[nodiscard]] double trimDb() const { return m_kept[masterTrim].first ? double(m_kept[masterTrim].second) : 0.0; }
            // Look-ahead of the master slots in internal frames: the Comp's (Dynamix and bus both hold 16, counted by the session) is not here; every other slot adds none.
            [[nodiscard]] uint32_t slotLatencyFrames() const
            {
                uint32_t sum = 0;
                for(const auto* slot : {&m_volume, &m_foundation, &m_tone, &m_res, &m_thd, &m_stereo, &m_des})
                    { uint32_t worst = 0; for(size_t i = 0; i < slot->modelCount(); ++i) worst = std::max(worst, slot->model(i)->latency()); sum += worst; }
                return sum;
            }
            // The De-esser's deepest reduction of the last block in dB (>= 0).
            [[nodiscard]] float deEsserGr() const { return m_desGr; }
            // r = LR / sqrt(LL RR) of the output image, -1..1 (0 for silence); the level of the side the Mono-below high-pass removed (linear RMS of the last block).
            [[nodiscard]] float correlation() const
            {
                const double d = m_corr[1] * m_corr[2];
                return d > 1e-12 ? float(std::clamp(m_corr[0] / std::sqrt(d), -1.0, 1.0)) : 0.0f;
            }
            [[nodiscard]] float removedSide() const { return m_removedLevel; }
            [[nodiscard]] bool neutral() const
            {
                return m_volume.model(0)->neutral() && m_foundation.model(0)->neutral() && m_tone.model(0)->neutral()
                    && m_res.model(0)->neutral() && !m_res.tailActive() && !m_thd.tailActive();
            }
            uint32_t takeFaults()
            {
                uint32_t c = m_faults;
                m_faults = 0;
                if(m_prepared) c += static_cast<ToneProcessor*>(m_tone.model(0))->takeFaults() + static_cast<ResonanceProcessor*>(m_res.model(0))->takeFaults()
                    + static_cast<HarmonicProcessor*>(m_thd.model(0))->takeFaults() + static_cast<TapeProcessor*>(m_thd.model(1))->takeFaults() + static_cast<StereoProcessor*>(m_stereo.model(0))->takeFaults() + static_cast<DeEsserProcessor*>(m_des.model(0))->takeFaults() + static_cast<SmoothDeEsserProcessor*>(m_des.model(1))->takeFaults();
                // Blocks the slots contained before the processor saw them (ProcessorSlot silences and resets a non-finite block, RC nan-denormal)
                uint32_t slots = 0;
                for(const auto* slot : {&m_volume, &m_foundation, &m_tone, &m_res, &m_thd, &m_stereo, &m_des}) slots += slot->nonFiniteCount();
                c += slots - m_slotFaultsSeen;
                m_slotFaultsSeen = slots;
                return c;
            }

        private:
            ProcessorSlot m_volume, m_foundation, m_tone, m_res, m_thd, m_stereo, m_des;
            std::array<double, 3> m_corr{};
            float m_desGr = 0.0f, m_removedLevel = 0.0f, m_legacyWidth = 100.0f, m_legacyBassHz = 0.0f;
            bool m_stereoOn = true;
            std::array<bool, 5> m_on{true, true, true, true, true};
            bool m_mdEqOn = true;
            std::array<std::pair<bool, float>, masterIdCount> m_kept{};
            std::array<float, 7> m_stagePeak{};
            std::array<float, compValueCount> m_comp = compDefaults;
            uint32_t m_faults = 0, m_slotFaultsSeen = 0;
            bool m_prepared = false, m_compDirty = true;
        };
    }
}
