#pragma once

#include "fnaMdVoiceFloat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // Independent original-DSP-derived Dynamix block candidate. No emulator,
    // firmware tables or GPL renderer. See docs/DSP-MD.md (Dynamix audio: original-instruction review and independent candidate).
    // Raw controls include an explicit HP coefficient whose knob map is unresolved.
    // Exactly 32 frames per call preserves original block-state precision/order.
    // This candidate is isolated; it does not activate the product master stage.
    class DynamixCandidate
    {
    public:
        static constexpr unsigned blockFrames = 32, storageFrames = 48, latencyFrames = 16;
        static constexpr double scale = 8388608.0, wideScale = 140737488355328.0;
        using Stereo = std::array<double, 2>;
        using Block = std::array<Stereo, blockFrames>;
        // Attack, release, makeup, HP, dry blend, low/high transfer boundaries,
        // knee offset/slope, upper offset/slope. Values are raw unsigned 24-bit words.
        using Controls = std::array<uint32_t, 11>;
        struct AnalysisState
        {
            Stereo low{}, high{}, previousInput{};
            double envelope = 0, previousEnvelope = 0, envelopeRate = 0, magnitude = 0, gain = 0;
            unsigned writeFrame = 0;
        };

        // Block-boundary control update, preserving detector and delay state.
        bool configure(const Controls& controls)
        {
            for(auto value : controls) if(value > 0xffffff) return false;
            for(unsigned i = 0; i < 7; ++i) if(controls[i] > 0x7fffff) return false;
            if(controls[6] <= controls[5] || controls[7] > 0x7fffff || controls[9] > 0x7fffff) return false;
            m_controls = controls;
            for(unsigned i = 0; i < controls.size(); ++i)
                m_values[i] = (controls[i] >= 0x800000 ? int64_t(controls[i]) - 0x1000000 : int64_t(controls[i])) / scale;
            m_configured = true;
            return true;
        }

        // Explicit controlled reset, not a claim about firmware boot initialization.
        // Both configure and reset are required, in either order. Reject a zero
        // rate here because it freezes the original detector from zero history.
        bool reset(uint32_t initialEnvelopeRate, uint32_t initialMagnitude = 0, uint32_t initialGain = 0x7fffff)
        {
            if(initialEnvelopeRate == 0 || initialEnvelopeRate > 0x7fffff ||
               initialMagnitude > 0x7fffff || initialGain > 0x7fffff) return false;
            initialize(initialEnvelopeRate, initialMagnitude, initialGain);
            return true;
        }

        // Observed cold-start signal state, before the first original audio block.
        // Preserve configured controls; this does not simulate firmware boot or
        // select a kit. Both words of the wide envelope are initialized to 0.3.
        // See docs/DSP-MD.md (Original Gate Box and Dynamix cold startup) for the original initialization comparison.
        bool resetOriginalStartup()
        {
            constexpr uint32_t seed = uint32_t(.3 * scale);
            initialize(seed, seed, seed);
            m_state.previousEnvelope = seed / scale;
            m_state.envelope = seed / scale + seed / wideScale;
            return true;
        }

        // Explicitly reproduce the historical frozen detector for offline oracle
        // diagnostics only. Normal audio setup must use reset with a nonzero rate.
        bool resetFrozenDetectorForAnalysis()
        {
            initialize(0, 0, 0x7fffff);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default) runs the same detector and the same decisions in double without the 24-bit floors of
        // every state read (the limits stay); Exact is the oracle with the recovered quantisation (fnaMdVoiceFloat.h; owner decision 2026-11-01).
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Signed normalized Q47 input boundary, quantized here from doubles.
        // Reject an invalid block atomically, before touching state or output.
        // Input/output may alias. Rendering allocates no memory and performs no I/O.
        bool processBlock(const Block& input, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processBlockFloat(input, output);
            return processBlockExact(input, output);
        }

        // The Float path keeps what makes the oracle's state history-independent (a silent detector settles on one lattice point, whatever came before:
        // Set A then Set B equals Set B fresh, bit for bit): every slow state is read and stored on the 24-bit grid (envelope, magnitude, gain, the
        // transfer, the energy, and the low-pass / high-pass states at the end of a block). What goes: the 48-bit floor of the input, the per-sample floors
        // inside the two fast detector filters and the output's floor.
        bool processBlockFloat(const Block& input, Block& output)
        {
            if(!m_configured || !m_initialized) return false;
            for(const auto& frame : input)
                for(double value : frame)
                    if(!std::isfinite(value) || value < -1 || value >= 1) return false;
            using mdvoice::satD;
            alignas(16) std::array<std::array<double, 2>, blockFrames> detector;
            alignas(16) std::array<double, blockFrames> energy, envelope, magnitude, transfer, gain;

            // store all 32 frames in the ring, then the detector's low-pass (the value before each update) and second-difference high-pass, two channels at a time
            constexpr double lowpass = double(0x4ccccd) / scale;
            const double damping = m_values[3];
            {
                double low0 = m_state.low[0], low1 = m_state.low[1];
                unsigned write = m_state.writeFrame;
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    const double a = input[frame][0], b = input[frame][1];
                    m_ring[write][0] = a; m_ring[write][1] = b;
                    detector[frame][0] = quantize(low0); detector[frame][1] = quantize(low1);
                    low0 += lowpass * (a - low0); low1 += lowpass * (b - low1);
                    write = write + 1 == storageFrames ? 0 : write + 1;
                }
                m_state.low[0] = quantize(low0); m_state.low[1] = quantize(low1); m_state.writeFrame = write;
            }
            {
                double high0 = m_state.high[0], high1 = m_state.high[1], prev0 = m_state.previousInput[0], prev1 = m_state.previousInput[1];
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    const double a = detector[frame][0], b = detector[frame][1];
                    high0 += .5 * (a - prev0) - damping * high0;
                    high1 += .5 * (b - prev1) - damping * high1;
                    prev0 = a; prev1 = b;
                    const double d0 = quantize(high0), d1 = quantize(high1);
                    energy[frame] = quantize(8 * (d0 * d0 + d1 * d1));
                }
                m_state.high[0] = quantize(high0); m_state.high[1] = quantize(high1); m_state.previousInput[0] = prev0; m_state.previousInput[1] = prev1;
            }

            // the trend-selected attack / release coefficient, the iterative magnitude and the gain: slow recursions on the 24-bit grid
            constexpr double trend = double(0x7fdf3b) / scale;
            {
                double env = m_state.envelope, previous = m_state.previousEnvelope, rate = m_state.envelopeRate;
                const double attack = m_values[0], release = m_values[1];
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    const double old = quantize(env);
                    envelope[frame] = old;
                    if(trend * previous > env) rate = attack;
                    if(trend * old > previous) rate = release;
                    previous = old;
                    env += rate * (energy[frame] - old);
                }
                m_state.envelope = env; m_state.previousEnvelope = previous; m_state.envelopeRate = rate;
            }
            {
                double mag = m_state.magnitude;
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    const double old = quantize(mag);
                    magnitude[frame] = old;
                    mag += envelope[frame] - old * old;
                }
                m_state.magnitude = quantize(mag);
            }
            {
                const double upperBound = m_values[6], kneeBound = m_values[5], upperSlope = m_values[10], upperOffset = m_values[9], kneeSlope = m_values[8], kneeOffset = m_values[7];
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    double value = magnitude[frame];
                    if(value > upperBound) value = value * upperSlope + upperOffset;
                    else if(value > kneeBound) value = value * kneeSlope + kneeOffset;
                    transfer[frame] = quantize(value);
                }
            }
            {
                double g = m_state.gain;
                for(unsigned frame = 0; frame < blockFrames; ++frame)
                {
                    const double old = quantize(g);
                    gain[frame] = old;
                    g += transfer[frame] - magnitude[frame] * old;
                }
                m_state.gain = quantize(g);
            }

            const double wet = quantize((8388607.0 / scale - m_values[4]) * m_values[2]);
            const double dry = double(m_controls[4] / 128) / scale;
            unsigned read = m_state.writeFrame;
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                const double total = satD(gain[frame] * wet) + dry;
                const auto& delayed = m_ring[read];
                read = read + 1 == storageFrames ? 0 : read + 1;
                output[frame][0] = satD(delayed[0] * total * 128);
                output[frame][1] = satD(delayed[1] * total * 128);
            }
            return true;
        }

        bool processBlockExact(const Block& input, Block& output)
        {
            if(!m_configured || !m_initialized) return false;
            for(const auto& frame : input)
                for(double value : frame)
                    if(!std::isfinite(value) || value < -1 || value >= 1) return false;
            std::array<Stereo, blockFrames> detector{};
            std::array<double, blockFrames> energy{}, envelope{}, magnitude{}, transfer{}, gain{};

            // Store all 32 frames before reading the 48-frame ring: effective
            // output latency is 16 frames, not the storage capacity of 48 frames.
            constexpr double lowpass = double(0x4ccccd) / scale;
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                for(unsigned channel = 0; channel < 2; ++channel)
                {
                    const auto sample = std::floor(input[frame][channel] * wideScale) / wideScale;
                    m_ring[m_state.writeFrame][channel] = sample;
                    const auto old = quantize(m_state.low[channel]);
                    detector[frame][channel] = old;
                    m_state.low[channel] += lowpass * (quantize(sample) - old);
                }
                m_state.writeFrame = (m_state.writeFrame + 1) % storageFrames;
            }
            for(auto& value : m_state.low) value = quantize(value);

            for(unsigned frame = 0; frame < blockFrames; ++frame)
                for(unsigned channel = 0; channel < 2; ++channel)
                {
                    const auto sample = detector[frame][channel];
                    m_state.high[channel] += .5 * (sample - m_state.previousInput[channel]) -
                                             m_values[3] * quantize(m_state.high[channel]);
                    m_state.previousInput[channel] = sample;
                    detector[frame][channel] = quantize(m_state.high[channel]);
                }
            for(auto& value : m_state.high) value = quantize(value);
            for(unsigned frame = 0; frame < blockFrames; ++frame)
                energy[frame] = quantize(8 * (detector[frame][0] * detector[frame][0] +
                                              detector[frame][1] * detector[frame][1]));

            // Recover the original trend-selected coefficient, including previous-
            // state output order. It is not a textbook current-input attack switch.
            constexpr double trend = double(0x7fdf3b) / scale;
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                const auto old = quantize(m_state.envelope);
                envelope[frame] = old;
                if(trend * m_state.previousEnvelope > m_state.envelope) m_state.envelopeRate = m_values[0];
                if(trend * old > m_state.previousEnvelope) m_state.envelopeRate = m_values[1];
                m_state.previousEnvelope = old;
                m_state.envelope += m_state.envelopeRate * (energy[frame] - old);
            }
            // Original nonlinear magnitude estimate is an iterative recurrence,
            // not a lookup table and not an instantaneous std::sqrt replacement.
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                const auto old = quantize(m_state.magnitude);
                magnitude[frame] = old;
                m_state.magnitude += envelope[frame] - old * old;
            }
            m_state.magnitude = quantize(m_state.magnitude);
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                auto value = magnitude[frame];
                if(value > m_values[6]) value = value * m_values[10] + m_values[9];
                else if(value > m_values[5]) value = value * m_values[8] + m_values[7];
                transfer[frame] = quantize(value);
            }
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                const auto old = quantize(m_state.gain);
                gain[frame] = old;
                m_state.gain += transfer[frame] - magnitude[frame] * old;
            }
            m_state.gain = quantize(m_state.gain);

            const auto wet = quantize((8388607.0 / scale - m_values[4]) * m_values[2]);
            const auto dry = double(m_controls[4] / 128) / scale;
            for(unsigned frame = 0; frame < blockFrames; ++frame)
            {
                const auto total = quantize(gain[frame] * wet) + dry;
                const auto& delayed = m_ring[(m_state.writeFrame + frame) % storageFrames];
                for(unsigned channel = 0; channel < 2; ++channel)
                    output[frame][channel] = quantize(std::floor(delayed[channel] * total * wideScale) / wideScale * 128);
            }
            return true;
        }

        AnalysisState stateForAnalysis() const { return m_state; }

        // Meter only (G1): dB the detector's gain takes off the output at the end of the last block, against the same block with the gain at
        // unity, through the dry blend and the makeup, so the makeup never hides it (>= 0). Reads the state; changes nothing.
        [[nodiscard]] double reductionDb() const
        {
            const auto wet = quantize((8388607.0 / scale - m_values[4]) * m_values[2]);
            const auto dry = double(m_controls[4] / 128) / scale;
            const auto unity = std::fabs(wet + dry), applied = std::fabs(std::clamp(m_state.gain, 0.0, 1.0) * wet + dry);
            if(!(unity > 1e-9) || !(applied > 1e-9)) return 0.0;
            return std::max(0.0, 20.0 * std::log10(unity / applied));
        }

    private:
        void initialize(uint32_t rate, uint32_t magnitude, uint32_t gain)
        {
            m_ring = {};
            m_state = {};
            m_state.envelopeRate = rate / scale;
            m_state.magnitude = magnitude / scale;
            m_state.gain = gain / scale;
            m_initialized = true;
        }
        static double quantize(double value)
        { return std::clamp(std::floor(value * scale), -scale, scale - 1) / scale; }
        Controls m_controls{};
        std::array<double, 11> m_values{};
        std::array<Stereo, storageFrames> m_ring{};
        AnalysisState m_state{};
        bool m_configured = false, m_initialized = false;
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
    };
}
