#pragma once
// DJ Filter: a one-knob performance filter, an insert kind (id 45, key "ins-djfilter") for buses and tracks. Our own code (a topology-preserving state
// variable filter after Zavalishin's "The Art of VA Filter Design"), nothing copied, nothing external. Gain staging: linear, so it works at any level and is not
// wrapped in LevelAligned.
//   * Sweep 0..100 %, 50 = centre = bypass (the signal passes bit for bit and the slot costs nothing). Left of centre is a low pass that closes from 22 kHz down
//     to 40 Hz, right of centre a high pass that opens from 20 Hz up to 8 kHz; both on an exponential law (equal musical steps).
//   * Resonance is fixed (k = 0.7, Q about 1.4: a gentle peak of about 3 dB at the cut-off, the classic DJ-mixer voice). The slope is 12 dB per octave.
//   * Smooth: the sweep position glides (12 ms one pole per block) and the filter coefficient is interpolated across the block, so a jump never zippers; near the
//     centre the filter is crossfaded in over the first 8 % of the throw, so leaving or entering the centre is continuous (no click at the bypass).
//   * Control-rate maths (tan, pow) once per block; process() has no libm, no allocation, no lock.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertDjFilter = 45;

        enum DjFilterParam : uint16_t { djFilterSweep = 0 };

        inline constexpr std::array<ParamSpec, 1> djFilterParams{{
            {djFilterSweep, "sweep", 0, 100, 50, 12.0f, ParamSpec::Lin},
        }};

        class DjFilterProcessor final : public MixProcessor
        {
        public:
            static constexpr float lowPassTop = 22000.0f, lowPassBottom = 40.0f, highPassBottom = 20.0f, highPassTop = 8000.0f;
            static constexpr float resonanceK = 0.7f;
            static constexpr float fadeIn = 0.08f;   // fraction of the throw over which the filter is crossfaded in from the centre
            static constexpr float deadZone = 0.6f; // percent: the centre snaps, so a 0..127 knob grid (63 and 64) both sit at the centre

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_coef = float(glideCoefficient(m_rate, 32, 12.0));
                reset();
                return true;
            }
            void reset() override
            {
                m_pos = m_target;
                for(auto& s : m_s) s = {};
                m_g = coefficientFor(m_pos); m_wet = 0.0f; m_fresh = true;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id != djFilterSweep || !std::isfinite(value)) return;
                const float p = std::clamp(value, 0.0f, 100.0f);
                m_target = std::fabs(p - 50.0f) < deadZone ? 0.0f : (p - 50.0f) * 0.02f;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_pos == 0.0f && m_target == 0.0f) { clearState(); return; }
                // glide the position once per block, interpolate the coefficient across it
                m_pos += (m_target - m_pos) * m_coef;
                if(std::fabs(m_target - m_pos) < 1e-4f) m_pos = m_target;
                const float to = coefficientFor(m_pos);
                const float from = m_fresh ? to : m_g;   // leaving the bypass: no sweep of the coefficient from a stale value
                const float mag = std::fabs(m_pos);
                const float wetTo = mag >= fadeIn ? 1.0f : mag / fadeIn, wetFrom = m_fresh ? 0.0f : m_wet;
                const float wetStep = n ? (wetTo - wetFrom) / float(n) : 0.0f;
                float wet = wetFrom;
                m_fresh = false;
                const bool high = m_pos > 0.0f;
                const float step = n ? (to - from) / float(n) : 0.0f;
                float g = from;
                for(uint32_t i = 0; i < n; ++i)
                {
                    g += step; wet += wetStep;
                    const float a1 = 1.0f / (1.0f + g * (g + resonanceK)), a2 = g * a1, a3 = g * a2;
                    float* io[2] = {l, r};
                    for(int c = 0; c < 2; ++c)
                    {
                        const float x = io[c][i];
                        auto& s = m_s[c];
                        const float v3 = x - s.ic2;
                        const float v1 = a1 * s.ic1 + a2 * v3;
                        const float v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
                        s.ic1 = 2.0f * v1 - s.ic1;
                        s.ic2 = 2.0f * v2 - s.ic2;
                        const float y = high ? x - resonanceK * v1 - v2 : v2;
                        io[c][i] = x + (y - x) * wet;
                    }
                }
                m_g = to; m_wet = wetTo;
                if(!(std::isfinite(m_s[0].ic1) && std::isfinite(m_s[0].ic2) && std::isfinite(m_s[1].ic1) && std::isfinite(m_s[1].ic2))) clearState();   // NaN recovery
                if(m_pos == 0.0f && m_target == 0.0f) clearState();
            }
            [[nodiscard]] bool tailActive() const override
            {
                if(m_pos != m_target || m_pos != 0.0f)
                {
                    const float e = std::fabs(m_s[0].ic1) + std::fabs(m_s[0].ic2) + std::fabs(m_s[1].ic1) + std::fabs(m_s[1].ic2);
                    return m_pos != m_target || e > 1e-9f;
                }
                return false;
            }
            [[nodiscard]] bool neutral() const override { return m_pos == 0.0f && m_target == 0.0f; }

        private:
            struct State { float ic1 = 0.0f, ic2 = 0.0f; };
            void clearState() { for(auto& s : m_s) s = {}; m_fresh = true; m_wet = 0.0f; }
            // the TPT coefficient g = tan(pi fc / fs) of a sweep position (-1 low pass closed .. 0 .. +1 high pass open)
            [[nodiscard]] float coefficientFor(const float pos) const
            {
                const float x = std::fabs(pos);
                float fc = pos < 0.0f ? lowPassTop * std::pow(lowPassBottom / lowPassTop, x) : highPassBottom * std::pow(highPassTop / highPassBottom, x);
                fc = std::min(fc, float(0.45 * m_rate));
                return float(std::tan(3.14159265358979323846 * double(fc) / m_rate));
            }
            double m_rate = 44100.0;
            float m_coef = 0.1f, m_pos = 0.0f, m_target = 0.0f, m_g = 0.0f, m_wet = 0.0f;
            bool m_fresh = true;
            std::array<State, 2> m_s{};
        };
    }
}
