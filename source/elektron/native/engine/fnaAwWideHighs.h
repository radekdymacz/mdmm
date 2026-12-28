#pragma once
// Our port of the Airwindows Wider followed by Sidepass as the Wide Highs insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0,
// docs/PROVENANCE.md "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M39 with Radek's decision 2026-10-24). The upstream *Proc.cpp files are
// vendored for the port test only (engine/third_party/airwindows/); this file is written for the engine. Wider and Sidepass run in that order on
// the stereo pair, so the highs get wide and the lows below the cutoff end up mono.
// What the two halves do (read from the sources):
//  * Wider: mid = L + R, side = L - R. The side is bent towards sin() (boosted: small sides grow, big ones saturate at the sine peak) and, because
//    the difference of the two density knobs is not zero, the side is also delayed by up to 20 samples at 44.1 kHz (pow(offset, 4) law) so the width
//    has a phase part as well as a level part. Out = (mid + side) / 2 and (mid - side) / 2.
//  * Sidepass: a one-pole low-pass of the side (iirAmount = Cutoff^3 / (rate / 44100)) is subtracted from the side, a high-pass: the side below the
//    cutoff goes away, so the lows are mono. Cutoff 0 changes nothing.
// Knobs: Width 0..100 % is Wider's Width (A = 0.5 + Width / 200; Center B stays 0.5, Dry/Wet C is fixed at wet, the slot Mix blends); Below 0..500 Hz is
// Sidepass's cutoff, A = cbrt(2 pi Below / 44100) so the nominal one-pole corner is Below. Width 0 and Below 0 together is neutral (slot skipped).
// Port changes: no dither and no tiny-noise line, a non-finite sample reads as 0 and a huge one is held at +-1000, sin() is a polynomial and
// 1 - cos(x) is 2 sin(x/2)^2 (no libm per sample), Dry/Wet is fixed at wet with no dry term (upstream's Wider adds dry * (1 - C / 2) on top of the
// wet, so C = 1 is 1.5 times the input level at a neutral setting; the port test compares against upstream minus 0.5 * dry), Width and Below glide over each block, the side delay line is written on every sample (upstream
// writes it only while the delay is not zero, which leaves stale samples behind when Width moves up from 0), the unreachable mid-delay branch is
// dropped, and when Below is 0 the Sidepass memory fades out by 0.1 % per sample instead of freezing as a DC offset on the side (upstream keeps
// subtracting its last value). No latency. tailActive() while the delay line, the side memory or a glide is still moving.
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
        inline constexpr uint16_t kindInsertWideHighs = 40;

        enum WideHighsParam : uint16_t { wideHighsWidth = 0, wideHighsBelow = 1 };

        inline constexpr std::array<ParamSpec, 2> wideHighsParams{{
            {wideHighsWidth, "width", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {wideHighsBelow, "below", 0, 500, 120, 0.0f, ParamSpec::Lin},
        }};

        // The upstream knob values the two halves get for a Width (percent) and a Below (Hz); the port test uses them for the reference.
        inline float wideHighsWiderA(const double widthPercent) { return float(0.5 + 0.5 * std::clamp(widthPercent, 0.0, 100.0) / 100.0); }
        inline float wideHighsSidepassA(const double belowHz) { return float(std::cbrt(6.283185307179586 * std::clamp(belowHz, 0.0, 500.0) / 44100.0)); }

        class WideHighsProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_scale = std::clamp((rate > 0 ? rate : 44100.0) / 44100.0, 0.25, 8.0);
                m_rate = rate > 0 ? rate : 44100.0;
                reset();
                return true;
            }

            void reset() override
            {
                m_width.cur = m_width.target;
                m_below.cur = m_below.target;
                m_delay.fill(0.0);
                m_count = 0;
                m_iir = 0.0;
                m_quiet = 1 << 20;
                derive();
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id == wideHighsWidth) m_width.target = std::clamp<double>(value, wideHighsParams[0].min, wideHighsParams[0].max);
                else if(id == wideHighsBelow) m_below.target = std::clamp<double>(value, wideHighsParams[1].min, wideHighsParams[1].max);
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                const double a = glideCoefficient(m_rate, n);
                const bool moved = m_width.step(a) | m_below.step(a);
                if(moved) derive();
                bool any = false;
                if(m_width.cur != 0.0) { wider(l, r, n); any = true; }
                if(m_below.cur != 0.0 || m_iir != 0.0) { sidepass(l, r, n); any = true; }
                if(!any) return;
                float peak = 0.0f;
                for(uint32_t k = 0; k < n; ++k) peak = std::max({peak, std::fabs(l[k]), std::fabs(r[k])});
                if(peak > 0.0f) m_quiet = 0; else m_quiet += n;
            }

            [[nodiscard]] bool stereo() const override { return true; }   // it works on the side: a track chain with it runs stereo
            [[nodiscard]] bool tailActive() const override
            {
                return m_width.cur != m_width.target || m_below.cur != m_below.target || m_iir != 0.0 || (m_width.cur != 0.0 && m_quiet < 4200);
            }
            [[nodiscard]] bool neutral() const override
            {
                return m_width.cur == 0.0 && m_width.target == 0.0 && m_below.cur == 0.0 && m_below.target == 0.0 && m_iir == 0.0;
            }

        private:
            void derive()
            {
                const float wa = wideHighsWiderA(m_width.cur);
                m_densitySide = (double(wa) * 2.0) - 1.0;
                double offset = m_densitySide / 2.0;   // (densityside - densitymid) / 2 with densitymid 0
                if(offset > 0) offset = awmath::sine(offset);
                offset = -(std::pow(offset, 4) * 20.0 * m_scale);
                m_near = int(std::floor(std::fabs(offset)));
                m_farLevel = std::fabs(offset) - m_near;
                m_nearLevel = 1.0 - m_farLevel;
                const double sa = double(wideHighsSidepassA(m_below.cur));
                m_iirAmount = m_below.cur == 0.0 ? 0.0 : std::pow(sa, 3) / m_scale;
            }

            void wider(float* l, float* r, const uint32_t n)
            {
                const double out = std::fabs(m_densitySide);
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double inL = awmath::sanitise(l[k]), inR = awmath::sanitise(r[k]);
                    const double mid = inL + inR;
                    double side = inL - inR;
                    if(m_densitySide != 0.0)
                    {
                        double b = std::min(std::fabs(side) * 1.57079633, 1.57079633);
                        if(m_densitySide > 0) b = awmath::sine(b);
                        else { const double h = awmath::sine(b * 0.5); b = 2.0 * h * h; }
                        side = side > 0 ? (side * (1 - out)) + (b * out) : (side * (1 - out)) - (b * out);
                    }
                    if(m_count < 1 || m_count > 2048) m_count = 2048;
                    m_delay[size_t(m_count + 2048)] = m_delay[size_t(m_count)] = side;
                    if(m_densitySide != 0.0)
                    {
                        side = m_delay[size_t(m_count + m_near)] * m_nearLevel;
                        side += m_delay[size_t(m_count + m_near + 1)] * m_farLevel;
                    }
                    m_count -= 1;
                    l[k] = float((mid + side) * 0.5);
                    r[k] = float((mid - side) * 0.5);
                }
            }

            void sidepass(float* l, float* r, const uint32_t n)
            {
                for(uint32_t k = 0; k < n; ++k)
                {
                    const double inL = awmath::sanitise(l[k]), inR = awmath::sanitise(r[k]);
                    const double mid = inL + inR;
                    double side = inL - inR;
                    if(m_iirAmount > 0.0) m_iir = (m_iir * (1 - m_iirAmount)) + (side * m_iirAmount);
                    else m_iir *= 0.999;
                    if(std::fabs(m_iir) < 1e-12) m_iir = 0.0;   // ends the tail
                    side -= m_iir;
                    l[k] = float((mid + side) / 2.0);
                    r[k] = float((mid - side) / 2.0);
                }
            }

            double m_rate = 44100.0, m_scale = 1.0;
            Glide m_width{50.0, 50.0}, m_below{120.0, 120.0};   // percent, Hz (the row defaults)
            double m_densitySide = 0.0, m_nearLevel = 1.0, m_farLevel = 0.0, m_iirAmount = 0.0, m_iir = 0.0;
            int m_near = 0, m_count = 0;
            uint32_t m_quiet = 1 << 20;
            std::array<double, 4099> m_delay{};
        };
    }
}
