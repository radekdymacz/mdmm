#pragma once

#include "fnaMdVoiceFloat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent recurrence measured against original instructions; see
    // MD-MASTER-EQ-AUDIO-REVIEW.md. This isolated research candidate requires raw
    // coefficients, including the five already-derived bell coefficients.
    // MasterEqControlCandidate supplies the separately verified coefficient generator.
    // Q47 dot-product rounding is documented in MD-MASTER-EQ-PRECISION.md.
    class MasterEqCandidate
    {
    public:
        static constexpr double sampleRate = 44100.0;
        static constexpr double wordScale = 8388608.0;
        static constexpr unsigned blockFrames = 32;
        struct Controls
        {
            // Feedforward current, feedforward previous, positive feedback.
            std::array<int32_t, 3> first{4194304, 0, 0};
            std::array<int32_t, 3> second{4194304, 0, 0};
            // Current input, previous two inputs, previous two outputs.
            // The entire dot product is multiplied by two.
            std::array<int32_t, 5> bell{4194304, 0, 0, 0, 0};
            int32_t gain = 131072; // Final multiplier is 256 * gain / 2^23.
        };

        bool prepare(double rate, const Controls& controls)
        {
            if(rate != sampleRate || !valid(controls)) return false;
            m_requested = m_active = controls;
            m_prepared = true;
            reset();
            return true;
        }

        void reset()
        {
            m_state = {};
            m_float = {};
            m_frame = 0;
            m_active = m_requested;
            latch();
        }

        // The product path (mdvoice::VoicePath::Float, the default): the same filters in double (the recovered Q47 dot-product roundings dropped, the
        // 48-bit limits kept); Exact is the oracle (fnaMdVoiceFloat.h; owner decision 2026-11-01). Chosen at construction; set before the first sample.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Original coefficients are read once per 32-frame DSP invocation.
        // Updates preserve all histories and latch at that boundary.
        bool setControls(const Controls& controls)
        {
            if(!valid(controls)) return false;
            m_requested = controls;
            return true;
        }

        // Signed PCM24 input; normalized double output retains visibility of the
        // original 48-bit comparison. No allocation, tables or emulator calls.
        bool process(int32_t left, int32_t right, double& outLeft, double& outRight)
        {
            if(!m_prepared || !word(left) || !word(right)) return false;
            if(m_frame == 0) { m_active = m_requested; latch(); }
            if(m_path == mdvoice::VoicePath::Float)
            {
                // Real-valued form of the recurrence below: a coefficient word is c / 2^23, a state is its Q47 value / 2^47, dot<N> is a plain
                // sum of products, the limits are the 48-bit ones (+-1).
                const std::array<double, 2> in{double(left) * (1.0 / wordScale), double(right) * (1.0 / wordScale)};
                const FloatCoefficients& k = m_latched;
                std::array<double, 2> out;
                for(unsigned channel = 0; channel < 2; ++channel)
                {
                    auto& f = m_float[channel];
                    const double x = in[channel];
                    const double first = mdvoice::satD(f.first), second = mdvoice::satD(f.second);
                    const double nextFirst = (k.first0 * x + k.first1 * f.input) + k.first2 * first;
                    const double nextSecond = (k.second0 * first + k.second1 * f.previousFirst) + k.second2 * second;
                    const double bell = mdvoice::satD(2.0 * ((k.bell0 * second + k.bell1 * f.input1) + (k.bell2 * f.input2 + k.bell3 * f.output1) + k.bell4 * f.output2));
                    f.first = nextFirst; f.second = nextSecond; f.input = x;
                    f.previousFirst = first; f.input2 = f.input1; f.input1 = second;
                    f.output2 = f.output1; f.output1 = bell;
                    out[channel] = mdvoice::satD(256.0 * k.gain * bell);
                }
                if(++m_frame == blockFrames)
                {
                    m_frame = 0;
                    // a decaying tail ends in exact zeros (no denormals): under 1e-16, two orders under the oracle's own Q47 step
                    for(auto& f : m_float)
                        for(double* v : {&f.first, &f.second, &f.input, &f.previousFirst, &f.input1, &f.input2, &f.output1, &f.output2}) mdvoice::flush(*v, 1.0e-16);
                }
                outLeft = out[0];
                outRight = out[1];
                return true;
            }
            const std::array<int32_t, 2> input{left, right};
            std::array<double, 2> output{};
            for(unsigned channel = 0; channel < 2; ++channel)
            {
                auto& s = m_state[channel];
                const int64_t x = input[channel];
                const int64_t first = limit(s.first), second = limit(s.second);
                // PCM24 feedforward products are already exact on the Q47 grid.
                const int64_t nextFirst = 2 * (int64_t(m_active.first[0]) * x +
                    int64_t(m_active.first[1]) * s.input) + dot<1>({m_active.first[2]}, {first});
                const int64_t nextSecond = dot<3>(m_active.second, {first, s.previousFirst, second});
                // Original scaling occurs after the dot-product quantization.
                const int64_t bell = limit(2 * dot<5>(m_active.bell,
                    {second, s.input1, s.input2, s.output1, s.output2}));
                s.first = nextFirst; s.second = nextSecond; s.input = x;
                s.previousFirst = first; s.input2 = s.input1; s.input1 = second;
                s.output2 = s.output1; s.output1 = bell;
                output[channel] = double(limit(256 * dot<1>({m_active.gain}, {bell}))) / 140737488355328.0;
            }
            if(++m_frame == blockFrames)
            {
                // The original saves low 48 bits of the shelf accumulators at
                // block boundaries. Normal measured controls stay in range;
                // this also makes the explicit raw-control overload policy clear.
                for(auto& s : m_state)
                {
                    s.first = wrap(s.first);
                    s.second = wrap(s.second);
                }
                m_frame = 0;
            }
            outLeft = output[0];
            outRight = output[1];
            return true;
        }

    private:
        static bool word(int32_t value) { return value >= -8388608 && value <= 8388607; }
        static bool valid(const Controls& c)
        {
            for(auto value : c.first) if(!word(value)) return false;
            for(auto value : c.second) if(!word(value)) return false;
            for(auto value : c.bell) if(!word(value)) return false;
            if(!word(c.gain) || c.gain < 0) return false;
            // Second-order poles inside or on the unit-circle boundary; reject unstable
            // arbitrary research controls before changing any running state.
            if(c.first[2] == -8388608 || c.second[2] == -8388608) return false;
            const int64_t a = int64_t(c.bell[3]) * 2;
            const int64_t b = int64_t(c.bell[4]) * 2;
            return 8388608 - a - b >= 0 && 8388608 + a - b >= 0 &&
                b >= -8388608 && b <= 8388608;
        }
        static int64_t limit(int64_t value)
        {
            return std::clamp<int64_t>(value, -140737488355328LL, 140737488355327LL);
        }
        static int64_t wrap(int64_t value)
        {
            const uint64_t bits = uint64_t(value) & 0xffffffffffffULL;
            return bits >= 0x800000000000ULL ? int64_t(bits) - 281474976710656LL : int64_t(bits);
        }
        template<std::size_t N>
        static int64_t dot(const std::array<int32_t,N>& coefficients, const std::array<int64_t,N>& values)
        {
            // Split the signed Q47 value into signed high24 and unsigned low24.
            // Accumulate every product before rounding: rounding products
            // individually loses carries between their fractional parts.
            // At most five Q23-by-24-bit products fit safely in each int64 sum.
            int64_t high = 0, low = 0;
            for(std::size_t i = 0; i < N; ++i)
            {
                const int64_t fraction = uint64_t(values[i]) & 0xffffffULL;
                high += int64_t(coefficients[i]) * ((values[i] - fraction) / 16777216);
                low += int64_t(coefficients[i]) * fraction;
            }
            const int64_t quotient = low / 8388608;
            return 2 * high + quotient - (low < 0 && low % 8388608 != 0 ? 1 : 0);
        }
        struct State
        {
            int64_t first = 0, second = 0, input = 0, previousFirst = 0;
            int64_t input1 = 0, input2 = 0, output1 = 0, output2 = 0;
        };
        struct FloatState { double first = 0, second = 0, input = 0, previousFirst = 0, input1 = 0, input2 = 0, output1 = 0, output2 = 0; };
        struct FloatCoefficients { double first0 = 0, first1 = 0, first2 = 0, second0 = 0, second1 = 0, second2 = 0, bell0 = 0, bell1 = 0, bell2 = 0, bell3 = 0, bell4 = 0, gain = 0; };
        void latch()
        {
            constexpr double u = 1.0 / wordScale;
            m_latched = {m_active.first[0] * u, m_active.first[1] * u, m_active.first[2] * u, m_active.second[0] * u, m_active.second[1] * u, m_active.second[2] * u,
                         m_active.bell[0] * u, m_active.bell[1] * u, m_active.bell[2] * u, m_active.bell[3] * u, m_active.bell[4] * u, m_active.gain * u};
        }
        Controls m_requested{}, m_active{};
        std::array<State, 2> m_state{};
        std::array<FloatState, 2> m_float{};
        FloatCoefficients m_latched{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        unsigned m_frame = 0;
        bool m_prepared = false;
    };
}
