#pragma once

#include "fnaGeneratedMdWave.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independently generated gains, measured against the isolated original six-bus
    // mixer. No firmware tables. Raw DSP controls are NOT front-panel knob values.
    // See docs/DSP-MD.md (Original six-bus mixer: fresh instruction oracle) and MD-MIXER-CONTROL-MAP.md.
    class MixerCandidate
    {
    public:
        static constexpr size_t tracks = 16;
        static constexpr uint32_t maximumWord = 0x7fffff;
        static constexpr double scale = 8388608.0;
        enum Bus : size_t { MainLeft, MainRight, ReverbLeft, ReverbRight, DelayLeft, DelayRight, BusCount };
        using Input = std::array<float, tracks>;
        using Output = std::array<float, BusCount>;
        struct Controls
        {
            uint32_t level = 0, pan = 0, reverb = 0, delay = 0;
        };

        // Measured stationary CPU conversion at nominal words (128 * knob).
        // Original LEVEL history/publication cadence is not reproduced here.
        // Normalized host velocity is quantized to MIDI 0..127; zero is FNA
        // silence, and >1 is an explicit FNA accent extension after conversion.
        static bool controlsFromKnobs(double volume, double level, double pan,
                                      double delay, double reverb, double velocity, Controls& out)
        {
            for(double value : {volume, level, pan, delay, reverb})
                if(!std::isfinite(value) || value < 0 || value > 127 || std::floor(value) != value) return false;
            const auto word=[](double knob) { return uint32_t(uint64_t(knob)*128); };
            return controlsFromWords(word(volume), word(level), word(pan), word(delay), word(reverb), velocity, out);
        }

        // The same arithmetic on 14-bit control words (128 * knob, or an LFO-modulated effective word
        // 0..16383: recovered, docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode))). LEVEL has no LFO destination.
        static bool controlsFromWords(uint32_t volume, uint32_t level, uint32_t pan,
                                      uint32_t delay, uint32_t reverb, double velocity, Controls& out)
        {
            for(uint32_t value : {volume, level, pan, delay, reverb}) if(value > 16383) return false;
            if(!std::isfinite(velocity) || velocity < 0 || velocity > 1.5) return false;
            const uint64_t l=level, v=volume;
            const auto midi=uint64_t(std::round(std::fmin(velocity,1.0)*127));
            const uint64_t levelVelocity=((l*l/256)*midi)/131072;
            uint64_t gain=levelVelocity*(v*v/131072);
            if(velocity>1) gain=uint64_t(std::floor(double(gain)*velocity));
            out={uint32_t(gain),uint32_t(uint64_t(pan)*512),
                 uint32_t(uint64_t(reverb)*reverb/32),uint32_t(uint64_t(delay)*delay/32)};
            return true;
        }

        // The sequencer path of the original (docs/SEQUENCER.md (Machinedrum sequencer in the live engine) "Accent"): the trig carries a velocity word V (-128 plain,
        // 128 + 2 * accent amount accented) and the level word is
        //   floor(floor(L * L / 256) * V / 131072) * floor(E * E / 131072)       (floor toward minus infinity, product last)
        // with L the LEVEL word and E the VOL word. A plain trig's word is negative: `inverted` says the track signal enters
        // the mixer with its polarity reversed, `out.level` is the magnitude. 64 of 64 predicted words matched the original.
        static bool controlsFromAccentWords(uint32_t volume, uint32_t level, uint32_t pan, uint32_t delay, uint32_t reverb,
                                            int32_t velocityWord, Controls& out, bool& inverted)
        {
            for(uint32_t value : {volume, level, pan, delay, reverb}) if(value > 16383) return false;
            if(velocityWord < -128 || velocityWord > 382) return false;
            const int64_t squared = int64_t(uint64_t(level) * level / 256);
            const int64_t product = squared * velocityWord;
            int64_t levelVelocity = product / 131072;
            if(product % 131072 != 0 && product < 0) --levelVelocity;       // floor, not truncation
            const int64_t gain = levelVelocity * int64_t(uint64_t(volume) * volume / 131072);
            inverted = gain < 0;
            out={uint32_t(gain < 0 ? -gain : gain),uint32_t(uint64_t(pan)*512),
                 uint32_t(uint64_t(reverb)*reverb/32),uint32_t(uint64_t(delay)*delay/32)};
            return true;
        }

        static bool controlsFromAccentKnobs(double volume, double level, double pan, double delay, double reverb,
                                            int32_t velocityWord, Controls& out, bool& inverted)
        {
            for(double value : {volume, level, pan, delay, reverb})
                if(!std::isfinite(value) || value < 0 || value > 127 || std::floor(value) != value) return false;
            const auto word=[](double knob) { return uint32_t(uint64_t(knob)*128); };
            return controlsFromAccentWords(word(volume), word(level), word(pan), word(delay), word(reverb), velocityWord, out, inverted);
        }

        // The six integer gain words of a track (main L/R, reverb send L/R, delay send L/R) from its controls. With a generated wave
        // the pan comes from the exact wave coefficients, without one from the cosine/sine law. The product's float mix graph
        // (fnaMixGraph.h) uses this too, so the gain law stays the recovered one; only the summing differs.
        // False (outputs untouched) for an out-of-range control or an unreadable wave.
        static bool gainWords(const Controls& controls, const GeneratedMdWave* wave, std::array<uint32_t, BusCount>& gains)
        {
            if(controls.level > maximumWord || controls.pan > maximumWord || controls.reverb > maximumWord || controls.delay > maximumWord)
                return false;
            const uint32_t pan = controls.pan > 0x7ecccd ? maximumWord : controls.pan;
            const auto send = [](uint32_t gain, uint32_t amount) {
                return static_cast<uint32_t>((uint64_t(gain) * amount) >> 23);
            };
            uint32_t left, right;
            if(wave)
            {
                const uint32_t index = pan / 1024;
                int32_t leftWave = 0, rightWave = 0;
                if(!wave->wordAt(index + 8192, leftWave) || !wave->wordAt(index, rightWave)) return false;
                const auto coefficient = [level = controls.level](int32_t word) {
                    return uint32_t((int64_t(word) * level) / static_cast<int64_t>(scale));
                };
                left = coefficient(leftWave); right = coefficient(rightWave);
            }
            else
            {
                constexpr double tau = 6.283185307179586476925286766559;
                const double angle = tau * (pan / 1024) / 32768.0;
                left = static_cast<uint32_t>(std::floor(std::cos(angle) * controls.level));
                right = static_cast<uint32_t>(std::floor(std::sin(angle) * controls.level));
            }
            gains = {left, right, send(left, controls.reverb), send(right, controls.reverb),
                     send(left, controls.delay), send(right, controls.delay)};
            return true;
        }

        // Preparation/control rate. Invalid configuration leaves the old gains intact.
        bool configureTrack(size_t track, Controls controls, uint32_t transitionSamples = 0)
        {
            std::array<uint32_t, BusCount> gains{};
            if(!valid(track, controls) || !gainWords(controls, nullptr, gains)) return false;
            installGains(track, gains, transitionSamples);
            return true;
        }

        // Exact generated-wave coefficient path for the recovered mixer.
        // Borrow the prepared wave only while configuring; no pointer or copy is
        // retained. An invalid wave/control request preserves existing gains.
        bool configureTrackWithWave(size_t track, Controls controls, const GeneratedMdWave& wave,
                                    uint32_t transitionSamples = 0)
        {
            std::array<uint32_t, BusCount> gains{};
            if(!valid(track, controls) || !gainWords(controls, &wave, gains)) return false;
            installGains(track, gains, transitionSamples);
            return true;
        }

        // One simultaneous frame from sixteen mono track outputs. Saturate only
        // AFTER summation, independently on all six buses; sends do not reduce dry.
        // Input is normalized signed PCM-domain audio. Output words retain measured
        // floor quantization. No allocation, locks, table access or trigonometry here.
        bool process(const Input& input, Output& output)
        {
            for(float sample : input)
                if(!std::isfinite(sample) || sample < -1 || sample > maximumWord / scale) return false;
            // Explicit FNA live-edit policy; stationary analysis defaults to zero
            // transition frames. Repeated targets preserve a ramp already in flight.
            for(size_t track=0; track<tracks; ++track)
                if(m_remaining[track])
                {
                    const auto remaining=m_remaining[track]--;
                    for(size_t bus=0; bus<BusCount; ++bus)
                        m_current[track][bus] = remaining == 1 ? m_gains[track][bus] :
                            m_current[track][bus] + (m_gains[track][bus]-m_current[track][bus])/remaining;
                }
            Output result{};
            for(size_t bus = 0; bus < BusCount; ++bus)
            {
                double sum = 0;
                for(size_t track = 0; track < tracks; ++track)
                    sum += m_current[track][bus] * double(input[track]);
                const auto word = std::floor(8 * sum);
                result[bus] = static_cast<float>(std::fmax(-scale, std::fmin(double(maximumWord), word)) / scale);
            }
            output = result;
            return true;
        }
        // Read-only: the gain a track currently applies to one bus, as a factor on its normalized input (the
        // mixer's own 8 / scale included). Used by the FNA AUX tap; changes nothing in the recovered path.
        double dryGain(size_t track, Bus bus) const { return track < tracks ? m_current[track][bus] * 8.0 / scale : 0.0; }
    private:
        static bool valid(size_t track, const Controls& controls)
        {
            return track < tracks && controls.level <= maximumWord && controls.pan <= maximumWord &&
                controls.reverb <= maximumWord && controls.delay <= maximumWord;
        }

        void installGains(size_t track, const std::array<uint32_t, BusCount>& gains, uint32_t transitionSamples)
        {
            if(gains != m_gains[track] || transitionSamples == 0)
            {
                m_gains[track] = gains;
                m_remaining[track] = transitionSamples;
                if(!transitionSamples)
                    for(size_t bus=0; bus<BusCount; ++bus) m_current[track][bus]=gains[bus];
            }
        }

        std::array<std::array<uint32_t, BusCount>, tracks> m_gains{};
        std::array<std::array<double, BusCount>, tracks> m_current{};
        std::array<uint32_t, tracks> m_remaining{};
    };
}
