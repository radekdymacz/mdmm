#pragma once
// Slot 8, Stereo (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, milestone M11): own M/S image control after the comp. It replaces fx::Width.
//   Mono below   the side signal goes through a 4th-order Linkwitz-Riley high-pass (two RBJ Butterworth biquads, double), 40..250 Hz, 0 = off.
//                Mid is never touched, so the mono sum is unchanged.
//   Enhance      0..100 %: a side-only high shelf (2 kHz, 0..+4 dB) and a side gain 0..+3 dB. No level compensation in 1.0.
// Project carry-over (the former Width settings, set by the session from the finish params): `legacyWidth` 0..200 % multiplies the side
// (the old width knob, 100 = no change) and `legacyBass` Hz joins the crossover as max(Mono below, legacyBass). They are separate inputs, so
// neither the Master screen nor an old project overwrites the other.
// Exact bypass when nothing is set. Meters: the energy of the side the high-pass removed (read by the session after each block).
// process() takes no lock, allocates nothing and calls no libm per sample.
#include "fnaMixProcessor.h"

#include <array>
#include <cmath>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindStereo = 12;
        enum StereoParam : uint16_t { stMonoBelow = 0, stEnhance = 1, stLegacyWidth = 2, stLegacyBass = 3 };
        inline constexpr std::array<ParamSpec, 4> stereoParams{{
            {stMonoBelow, "mono below", 0, 250, 0, 5.0f, ParamSpec::Log},   // Hz, 0 = off, else 40..250 (the Master screen's default is 80, sent by the page)
            {stEnhance, "enhance", 0, 100, 0, 5.0f, ParamSpec::Lin},         // percent
            {stLegacyWidth, "width (project)", 0, 200, 100, 5.0f, ParamSpec::Lin},
            {stLegacyBass, "bass mono (project)", 0, 250, 0, 5.0f, ParamSpec::Step},
        }};

        class StereoProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, uint32_t) override { m_rate = rate; reset(); return true; }
            void reset() override
            {
                m_enh.cur = m_enh.target; m_wid.cur = m_wid.target; m_hp.cur = m_hp.target; m_hz.cur = m_hz.target;
                clearState();
                design();
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                case stMonoBelow: m_mono = value < 20.0f ? 0.0 : std::clamp(double(value), 40.0, 250.0); retarget(); break;
                case stEnhance: m_enh.target = std::clamp(double(value), 0.0, 100.0); break;
                case stLegacyWidth: m_wid.target = std::clamp(double(value), 0.0, 200.0) - 100.0; break;
                case stLegacyBass: m_legacy = value < 20.0f ? 0.0 : std::clamp(double(value), 40.0, 250.0); retarget(); break;
                default: break;
                }
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) { clearState(); m_removed = 0.0; return; }
                const double a = glideCoefficient(m_rate, n, 5.0);
                bool moved = m_enh.step(a);
                moved = m_wid.step(a) || moved;
                moved = m_hp.step(a) || moved;
                if(m_hp.cur > 0.0 && m_hzJump) { m_hz.cur = m_hz.target; m_hzJump = false; moved = true; }
                else moved = m_hz.step(a) || moved;
                if(moved) design();
                const bool hpOn = m_hp.cur > 0.0, shelfOn = m_enh.cur > 0.0;
                const double mixHp = m_hp.cur, sideGain = m_gain;
                double removed = 0.0;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double mid = 0.5 * (double(l[i]) + double(r[i]));
                    double side = 0.5 * (double(l[i]) - double(r[i]));
                    if(hpOn)
                    {
                        const double y = run(m_hp2, run(m_hp1, side));
                        const double out = side + (y - side) * mixHp;
                        removed += (side - out) * (side - out);
                        side = out;
                    }
                    if(shelfOn) side = run(m_shelf, side);
                    side *= sideGain;
                    l[i] = float(mid + side);
                    r[i] = float(mid - side);
                }
                m_removed = removed;
                if(!std::isfinite(removed + m_hp1.z1 + m_hp2.z1 + m_shelf.z1 + m_hp1.z2 + m_hp2.z2 + m_shelf.z2))
                { clearState(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); m_removed = 0.0; ++m_faults; }
            }
            [[nodiscard]] bool tailActive() const override { return !neutral(); }
            [[nodiscard]] bool neutral() const override { return m_enh.settledAtZero() && m_wid.settledAtZero() && m_hp.settledAtZero(); }
            // Sum of squares of the side the high-pass removed in the last block (0 while it is off).
            [[nodiscard]] double removedEnergy() const { return m_removed; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }

        private:
            struct Biquad { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; };
            static double run(Biquad& q, const double x)   // transposed direct form II
            {
                const double y = q.b0 * x + q.z1;
                q.z1 = q.b1 * x - q.a1 * y + q.z2;
                q.z2 = q.b2 * x - q.a2 * y;
                return y;
            }
            void clearState() { m_hp1.z1 = m_hp1.z2 = m_hp2.z1 = m_hp2.z2 = m_shelf.z1 = m_shelf.z2 = 0.0; }
            void retarget()
            {
                const double hz = std::max(m_mono, m_legacy);
                m_hp.target = hz > 0.0 ? 1.0 : 0.0;
                if(hz > 0.0)
                {
                    if(m_hp.cur == 0.0) m_hzJump = true;   // coming from off: no sweep from an old frequency
                    m_hz.target = hz;
                }
            }
            void design()
            {
                constexpr double pi = 3.14159265358979323846;
                const double fc = m_hz.cur > 0.0 ? m_hz.cur : 80.0;
                {
                    const double w = 2.0 * pi * fc / m_rate, c = std::cos(w), alpha = std::sin(w) / (2.0 * 0.70710678118654752);
                    const double a0 = 1.0 + alpha;
                    Biquad q;
                    q.b0 = (1.0 + c) * 0.5 / a0; q.b1 = -(1.0 + c) / a0; q.b2 = q.b0; q.a1 = -2.0 * c / a0; q.a2 = (1.0 - alpha) / a0;
                    m_hp1.b0 = m_hp2.b0 = q.b0; m_hp1.b1 = m_hp2.b1 = q.b1; m_hp1.b2 = m_hp2.b2 = q.b2; m_hp1.a1 = m_hp2.a1 = q.a1; m_hp1.a2 = m_hp2.a2 = q.a2;
                }
                const double e = m_enh.cur / 100.0;
                {
                    // RBJ high shelf, 2 kHz, slope 1, gain 4 e dB
                    const double A = std::pow(10.0, 4.0 * e / 40.0), w = 2.0 * pi * 2000.0 / m_rate, c = std::cos(w), s = std::sin(w);
                    const double alpha = s * 0.5 * std::sqrt(2.0), k = 2.0 * std::sqrt(A) * alpha;
                    const double a0 = (A + 1.0) - (A - 1.0) * c + k;
                    m_shelf.b0 = A * ((A + 1.0) + (A - 1.0) * c + k) / a0;
                    m_shelf.b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * c) / a0;
                    m_shelf.b2 = A * ((A + 1.0) + (A - 1.0) * c - k) / a0;
                    m_shelf.a1 = 2.0 * ((A - 1.0) - (A + 1.0) * c) / a0;
                    m_shelf.a2 = ((A + 1.0) - (A - 1.0) * c - k) / a0;
                }
                m_gain = std::pow(10.0, 3.0 * e / 20.0) * (100.0 + m_wid.cur) / 100.0;
            }
            double m_rate = 44100.0, m_mono = 0.0, m_legacy = 0.0, m_gain = 1.0, m_removed = 0.0;
            Glide m_enh, m_wid, m_hp, m_hz;   // m_wid holds width - 100 so that rest is zero
            Biquad m_hp1, m_hp2, m_shelf;
            bool m_hzJump = false;
            uint32_t m_faults = 0;
        };
    }
}
