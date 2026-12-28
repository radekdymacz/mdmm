#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent floating-point realization of the second-order pole/zero
    // topology recorded in the MD track-EQ review. Physical pole/zero controls
    // are analysis inputs, NOT a recovered front-panel parameter mapping.
    // No firmware tables or reference implementation are used here.
    class TrackEqCandidate
    {
    public:
        struct Design
        {
            double poleHz = 1000;
            double zeroHz = 1000;
            double poleRadius = 0;
            double zeroRadius = 0;
            double gain = 1;
        };

        // Candidate approximation fitted to the recovered DSP-domain control
        // experiment, NOT the firmware CPU/front-panel map. See MD-EQ-IMPLEMENTATION.
        // The pole/zero family is recovered; damping uses an independent compact
        // fit. Reference-stage gain is explicitly multiplied by eight. DC is unity
        // below the recovered high-frequency scalar clamps, and changes above them.
        static bool designFromReferenceControls(double sampleRate, double frequencyControl,
                                                double gainControl, Design& result)
        {
            if(!std::isfinite(sampleRate) || sampleRate <= 0 ||
               !std::isfinite(frequencyControl) || !std::isfinite(gainControl) ||
               frequencyControl < 0 || frequencyControl > 127 || gainControl < 0 || gainControl > 127 ||
               std::floor(frequencyControl) != frequencyControl || std::floor(gainControl) != gainControl)
                return false;
            const auto frequency = 20 * std::pow(1000., frequencyControl / 128.);
            if(frequency >= sampleRate * .5) return false;
            if(gainControl == 63)
            {
                result = {frequency, frequency, 0, 0, 1};
                return true;
            }
            const bool cut = gainControl < 63;
            const auto x = cut ? gainControl / 64. : (gainControl - 64.) / 64.;
            const auto logDamping = cut
                ? -0.3234515844 + x * (-0.2817694031 + x * (-0.1899755062 + x * 0.07395071495))
                : -1.4131813618 + x * (-0.4416788571 + x * (0.07830144240 + x * 0.02693065824));
            const auto poleDamping = std::exp(logDamping);
            const auto zeroDamping = poleDamping * std::pow(10., (gainControl - 63.) * 15. / (64. * 20.));
            if(poleDamping >= 1 || zeroDamping >= 1) return false;
            constexpr double tau = 6.283185307179586476925286766559;
            const auto omega = tau * frequency / sampleRate;
            Design candidate;
            candidate.poleHz = frequency * std::sqrt(1 - poleDamping * poleDamping);
            candidate.zeroHz = frequency * std::sqrt(1 - zeroDamping * zeroDamping);
            candidate.poleRadius = std::exp(-omega * poleDamping);
            candidate.zeroRadius = std::exp(-omega * zeroDamping);
            const auto dc = [=](double radius, double hz) {
                // Stable form of 1 - 2*r*cos(theta) + r*r at low frequencies.
                const auto sine = std::sin(tau * hz / sampleRate * .5);
                return (1-radius)*(1-radius) + 4*radius*sine*sine;
            };
            // Original scalar normalization saturates before division, using
            // the intended denominator even when feedback subsequently saturates.
            candidate.gain = std::min(2., dc(candidate.poleRadius, candidate.poleHz)) /
                             dc(candidate.zeroRadius, candidate.zeroHz);
            const auto feedback = 2*candidate.poleRadius*std::cos(tau*candidate.poleHz/sampleRate);
            if(feedback < -1)
                candidate.poleHz = sampleRate/tau * std::acos(-1/(2*candidate.poleRadius));
            if(!std::isfinite(candidate.gain)) return false;
            result = candidate;
            return true;
        }

        // Coefficient design runs at control rate, outside the sample loop.
        // Invalid plans leave both coefficients and state unchanged. Zero transition
        // samples applies a new plan immediately; reset also finishes any ramp.
        bool configure(double sampleRate, const Design& design, uint32_t transitionSamples = 0)
        {
            if(!std::isfinite(sampleRate) || sampleRate <= 0 ||
               !std::isfinite(design.poleHz) || !std::isfinite(design.zeroHz) ||
               !std::isfinite(design.poleRadius) || !std::isfinite(design.zeroRadius) ||
               !std::isfinite(design.gain) || design.poleHz < 0 || design.zeroHz < 0 ||
               design.poleHz >= sampleRate * 0.5 || design.zeroHz >= sampleRate * 0.5 ||
               design.poleRadius < 0 || design.poleRadius >= 1 ||
               design.zeroRadius < 0 || design.zeroRadius > 1 || design.gain < 0)
                return false;
            constexpr double tau = 6.283185307179586476925286766559;
            const auto b1 = -2 * design.gain * design.zeroRadius * std::cos(tau * design.zeroHz / sampleRate);
            const auto b2 = design.gain * design.zeroRadius * design.zeroRadius;
            if(!std::isfinite(b1) || !std::isfinite(b2)) return false;
            const Coefficients next{design.gain, b1, b2,
                -2 * design.poleRadius * std::cos(tau * design.poleHz / sampleRate),
                design.poleRadius * design.poleRadius};
            // Repeated plans must not extend an in-flight transition. This live
            // edit policy is independent dezippering, not a recovered MD EQ law.
            if(next == m_target && transitionSamples != 0) return true;
            m_target = next;
            for(auto& channel : m_channels)
            {
                channel.remaining = transitionSamples;
                if(transitionSamples == 0)
                {
                    channel.coefficients = m_target;
                    channel.step = {};
                }
                else
                    for(size_t i = 0; i < m_target.size(); ++i)
                        channel.step[i] = (m_target[i] - channel.coefficients[i]) / transitionSamples;
            }
            return true;
        }

        void reset()
        {
            for(auto& channel : m_channels)
            {
                channel.coefficients = m_target;
                channel.step = {};
                channel.remaining = 0;
                channel.history = {};
            }
        }

        // Independent stereo histories; no allocation, transcendental functions,
        // clipping or hidden normalization in the audio sample operation.
        float process(float input, size_t channel)
        {
            if(channel >= m_channels.size()) return 0;
            auto& state = m_channels[channel];
            if(state.remaining != 0)
            {
                for(size_t i = 0; i < m_target.size(); ++i)
                    state.coefficients[i] += state.step[i];
                if(--state.remaining == 0) state.coefficients = m_target;
            }
            const auto& c = state.coefficients;
            const double output = c[0] * input + state.history[0];
            state.history[0] = c[1] * input - c[3] * output + state.history[1];
            state.history[1] = c[2] * input - c[4] * output;
            return static_cast<float>(output);
        }

    private:
        using Coefficients = std::array<double, 5>; // b0, b1, b2, a1, a2
        struct Channel
        {
            Coefficients coefficients{1, 0, 0, 0, 0};
            Coefficients step{};
            std::array<double, 2> history{};
            uint32_t remaining = 0;
        };
        Coefficients m_target{1, 0, 0, 0, 0};
        std::array<Channel, 2> m_channels{};
    };
}
