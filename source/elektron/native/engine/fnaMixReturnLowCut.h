#pragma once
// Return input low cut (docs/PHYSICS-MACHINES.md "Effects", milestone P8): a 2nd-order Butterworth high-pass in front of a return's effect, so the low end of
// every send stays dry and mono (the usual 140-200 Hz send filter). It is a parameter of the return (id returnLowCutId, key "retlow", one knob row on every
// return kind of contract/schema/effect-kinds.json), not an insert: a return's inserts run after its effect.
// Off (0 Hz, the default) is an exact bypass: the filter is skipped, so every return renders bit-identically to a build without it. Linear, so it needs no level
// alignment. A trapezoidal state-variable filter (stable while the cut moves), per sample, no libm and no allocation in process(); the cut is set at control rate.
// A high-pass has no tail of its own: the state decays with the signal, so it adds nothing to a return's rest.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        // The return parameter id of the low cut (the shared return name table; the value is Hz, 0 = off).
        inline constexpr uint16_t returnLowCutId = 110;
        inline constexpr float returnLowCutMaxHz = 500.0f, returnLowCutMinHz = 20.0f;

        class ReturnLowCut
        {
        public:
            // hz <= 0 switches it off; above 0 the cut stands at hz, never below returnLowCutMinHz. Control rate.
            void set(const float hz, const double rate)
            {
                if(!(hz > 0.0f) || !(rate > 0.0)) { m_on = false; clear(); return; }
                const double f = std::clamp(double(hz), double(returnLowCutMinHz), double(returnLowCutMaxHz));
                const double g = std::tan(3.14159265358979323846 * f / rate), k = 1.4142135623730951;   // Butterworth: 1/Q = sqrt 2
                m_a1 = float(1.0 / (1.0 + g * (g + k)));
                m_a2 = float(g * m_a1);
                m_a3 = float(g * double(m_a2));
                m_k = float(k);
                m_hz = hz;
                m_on = true;
            }
            [[nodiscard]] bool on() const { return m_on; }
            [[nodiscard]] float hz() const { return m_on ? m_hz : 0.0f; }
            void clear() { for(auto& c : m_s) c = State{}; }
            // In place, n samples of each channel.
            void process(float* l, float* r, const uint32_t n)
            {
                run(m_s[0], l, n);
                run(m_s[1], r, n);
            }
        private:
            struct State { float ic1 = 0.0f, ic2 = 0.0f; };
            void run(State& s, float* x, const uint32_t n) const
            {
                float ic1 = s.ic1, ic2 = s.ic2;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float in = x[i];
                    const float v3 = in - ic2;
                    const float v1 = m_a1 * ic1 + m_a2 * v3;
                    const float v2 = ic2 + m_a2 * ic1 + m_a3 * v3;
                    ic1 = 2.0f * v1 - ic1;
                    ic2 = 2.0f * v2 - ic2;
                    x[i] = in - m_k * v1 - v2;
                }
                if(std::fabs(ic1) < 1e-20f) ic1 = 0.0f;   // no denormals in the decay
                if(std::fabs(ic2) < 1e-20f) ic2 = 0.0f;
                s.ic1 = ic1; s.ic2 = ic2;
            }
            bool m_on = false;
            float m_a1 = 0.0f, m_a2 = 0.0f, m_a3 = 0.0f, m_k = 1.4142135f, m_hz = 0.0f;
            State m_s[2]{};
        };
    }
}
