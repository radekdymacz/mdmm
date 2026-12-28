#pragma once
// Tape Stop: a transition effect, an insert kind (id 55, key "ins-tapestop") for a track, a bus or the main bus. Our own code. Switch Stop on and the sound slows down like a
// tape machine whose motor was cut: the pitch falls and the sound drags to a halt over Time (docs/genres/11-techno-sound-design-gaps.md row 48). Switch it off and the tape
// spins up again over Start, back to the live sound. Mapped to a macro or a p-lock it is the "tape stop" fill on the last bar of a phrase.
//   * It records the input into a 4.3 s ring from the moment Stop goes on. The read head starts on the write head and slows linearly from full speed to 0 over Time, so the
//     pitch falls in a straight line down to nothing and the head lags the live sound by up to half of Time. At speed 0 the output is silence (exactly 0).
//   * Stop off: the head speeds up linearly over Start; when it reaches full speed it is 20 ms-crossfaded onto the live sound, so the lag is not carried on. A Stop that
//     comes during the spin-up simply slows from where the head is.
//   * Live (Stop off, nothing running) is bit for bit the input: neutral() is true, so the slot is skipped and costs nothing.
// Linear interpolation on the read head, per sample, no libm; allocation only in prepare() (4.3 s of two float channels: 1.65 MB at 48 kHz, 3.3 MB at 96 kHz).
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertTapeStop = 55;

        enum TapeStopParam : uint16_t { tsStop, tsTime, tsStart, tsCount };

        inline constexpr std::array<ParamSpec, tsCount> tapeStopParams{{
            {tsStop,  "tsstop",  0,   1,    0,     0.0f, ParamSpec::Step},
            {tsTime,  "tstime",  100, 4000, 992.0f, 0.0f, ParamSpec::Log},
            {tsStart, "tsstart", 50,  2000, 405.0f, 0.0f, ParamSpec::Log},
        }};

        class TapeStop final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_len = size_t(std::ceil(4.3 * rate)) + 8;
                m_ring[0].assign(m_len, 0.0f); m_ring[1].assign(m_len, 0.0f);
                m_fadeStep = float(1.0 / (0.020 * rate));
                for(size_t i = 0; i < tsCount; ++i) m_p[i] = tapeStopParams[i].def;
                design();
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& r : m_ring) std::fill(r.begin(), r.end(), 0.0f);
                m_state = Live; m_w = 0; m_lag = 0.0; m_speed = 1.0f; m_fade = 0.0f; m_quiet = false; m_quietIn = m_len;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= tsCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, tapeStopParams[id].min, tapeStopParams[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                float peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float x[2] = {std::isfinite(l[i]) ? l[i] : 0.0f, std::isfinite(r[i]) ? r[i] : 0.0f};
                    // the state machine, once per sample
                    if(m_state == Live && m_stop) { m_state = Stopping; m_lag = 0.0; m_speed = 1.0f; m_quietIn = m_len; }   // the head reads only what is written from here on
                    else if((m_state == Stopping || m_state == Stopped) && !m_stop) m_state = Starting;
                    else if(m_state == Starting && m_stop) m_state = Stopping;
                    if(m_state == Live) { l[i] = x[0]; r[i] = x[1]; continue; }
                    m_ring[0][m_w] = x[0]; m_ring[1][m_w] = x[1];
                    if(std::max(std::fabs(x[0]), std::fabs(x[1])) >= restFloorMix) m_quietIn = 0; else if(m_quietIn < m_len) ++m_quietIn;
                    float y[2] = {0.0f, 0.0f};
                    if(m_state == Stopping) { m_speed -= m_decel; if(m_speed <= 0.0f) { m_speed = 0.0f; m_state = Stopped; } }
                    else if(m_state == Starting) { m_speed += m_accel; if(m_speed >= 1.0f) { m_speed = 1.0f; m_state = Fade; m_fade = 0.0f; } }
                    if(m_state != Stopped)
                    {
                        // the head moves by its speed while the write head moves by 1, so it falls behind by (1 - speed) a sample; it may never fall further behind than the ring holds
                        m_lag = std::min(m_lag + double(1.0f - m_speed), double(m_len) - 4.0);
                        double rp = double(m_w) - m_lag;
                        if(rp < 0.0) rp += double(m_len);
                        const size_t i0 = size_t(rp) % m_len, i1 = (i0 + 1) % m_len;
                        const float frac = float(rp - std::floor(rp));
                        for(int c = 0; c < 2; ++c) y[c] = m_ring[size_t(c)][i0] + (m_ring[size_t(c)][i1] - m_ring[size_t(c)][i0]) * frac;
                        if(m_state == Fade)
                        {
                            m_fade += m_fadeStep;
                            const float c = std::min(1.0f, m_fade);
                            for(int k = 0; k < 2; ++k) y[k] += (x[k] - y[k]) * c;
                            if(m_fade >= 1.0f) m_state = Live;
                        }
                    }
                    if(++m_w >= m_len) m_w = 0;
                    l[i] = y[0]; r[i] = y[1];
                    peak = std::max(peak, std::max(std::fabs(y[0]), std::fabs(y[1])));
                }
                m_quiet = peak > 1e-9f;
                            }
            [[nodiscard]] bool tailActive() const override { return m_state == Stopped ? (m_quiet && !m_stop) : (m_state != Live); }
            [[nodiscard]] bool neutral() const override { return m_state == Live && !m_stop; }
            // Stored sound that can still come out (MixGraph::trackTail): off the live sound while the ring has held sound above the floor within its length
            // (a stopped head plays it when Stop goes off). A ring of silence is not pending, so a stopped tape lets its track rest.
            [[nodiscard]] bool pending() const override { return m_state != Live && m_quietIn < m_len; }

        private:
            enum State : uint8_t { Live, Stopping, Stopped, Starting, Fade };
            void design()
            {
                m_stop = m_p[tsStop] >= 0.5f;
                m_decel = float(1.0 / (double(m_p[tsTime]) * 0.001 * m_rate));
                m_accel = float(1.0 / (double(m_p[tsStart]) * 0.001 * m_rate));
            }
            double m_rate = 44100.0;
            std::array<float, tsCount> m_p{};
            std::array<std::vector<float>, 2> m_ring;
            size_t m_len = 0, m_w = 0;
            double m_lag = 0.0;   // how far the read head is behind the write head, in samples
            float m_speed = 1.0f, m_decel = 0.0f, m_accel = 0.0f, m_fade = 0.0f, m_fadeStep = 0.01f;
            State m_state = Live;
            bool m_stop = false, m_quiet = false;
            size_t m_quietIn = 0;   // frames written into the ring since the last one above mix::restFloorMix (saturates at m_len)
        };
    }
}
