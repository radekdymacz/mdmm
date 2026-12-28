#pragma once

// CHAOS (machine id 127, docs/PHYSICS-MACHINES.md "CHAOS voice", docs/machines/chaos.review.md): a three-variable strange attractor integrated at audio rate; the
// waveform is the trajectory. FNA design, own code, from published maths (docs/PROVENANCE.md "Attractor core and CHAOS voice"): the ten systems of the attractor
// core (fnaAttractor.h), classical RK4, a 47-tap half-band decimator (the CIRCUIT machine's, shared), the Benettin renormalisation for the Lyapunov helper.
//
// How it plays a note.
//  1. The pitch trick: model time per second = the orbit time of the Character point x the note's frequency, so the mean orbit period is the note's period. The orbit
//     time is measured offline per coordinate (the dominant autocorrelation period, attractors.measured.json) and mixed by the Axis weights, so the pitch holds on every
//     axis. At Character 0 every system is a regular orbit (a pure tone at the note, measured within 5 cents).
//  2. The model step per oversampled sample is split into equal sub-steps of at most the system's stable RK4 step `hv`, at most 8 of them; above that the pitch stops
//     rising (the top note of the system, about 6 kHz for Lorenz).
//  3. The output is centred and scaled by the pre-measured centre and half-extent at the Character point (interpolated), so level and DC stay put when Character moves.
//  4. 2x oversampling, decimated by circuit::HalfBand (Chua's corners and Rossler's z spikes alias otherwise).
//  5. Trajectory B (only while Drift > 0) starts next to A (1e-4 .. 0.1 of x) and diverges; the output blends A with (B - A) / 2.
//  6. Guard: a non-finite state or one beyond 4 x the extent restarts A (and B) at the Character point's start state, with a 2 ms fade; `restarts()` counts them (the
//     test requires zero over the knob grid).
//  7. A sine sub an octave down (phase from the note), white noise (own xorshift, fixed seed) and the level. The cascaded low-pass stages are the Monomachine chain's
//     two filters, a wave folder is the Fold insert (kind 67); neither is built again here.
// A note starts at the grid point's own state on the attractor (no transient to integrate, nothing allocated, no table lookup beyond the Character interpolation), so
// the same knobs give the same hit. State is double; the output is float. The cell holds no allocation and `renderChainBlock` takes no lock, no file, no JSON.

#include "fnaAttractor.h"
#include "fnaCircuit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    class ChaosCandidate
    {
    public:
        static constexpr size_t parameterCount = 8;
        static constexpr size_t maxWord = 16383;
        static constexpr size_t chainFrames = 16;
        static constexpr int maxSubSteps = 8;
        // The output calibration: a default hit peaks near -24 dBFS at the main output of a bare session (docs/MIXER.md gain staging, fnaMachineKitTest).
        static constexpr float outputCalibration = 0.487f;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        // SYS PTCH CHAR AXIS DRFT SUB NOIS LVL: Lorenz, C4, a regular orbit just before the chaos starts, the x axis, one trajectory, no sub, no noise, level 100.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {0, 64, 12, 0, 0, 0, 0, 100}; }
        static Raw defaultControls() { Raw raw; fromKnobs(defaultKnobs(), raw); return raw; }

        // The knob laws (docs/machines/chaos.review.md, parameter matrix). k = knob 0..127 (fractional for a word between steps).
        static int systemOf(const double k) { const int s = int(k * double(attractor::systemCount) / 128.0); return s < 0 ? 0 : s >= attractor::systemCount ? attractor::systemCount - 1 : s; }   // ten zones
        static double noteOf(const double k) { return 12.0 + 0.75 * k; }                                    // C0 .. 107.25 (the pitch of the orbit)
        static double frequencyOf(const double note) { return 440.0 * std::exp2((note - 69.0) / 12.0); }
        static double driftOffset(const double k) { return k <= 0.0 ? 0.0 : 1e-4 * std::pow(1000.0, (k - 1.0) / 126.0); }   // B's start offset in x: 1e-4 .. 0.1
        static double subGainOf(const double k) { return 0.5 * k / 127.0; }
        static double noiseGainOf(const double k) { const double x = k / 127.0; return 0.35 * x * x; }       // felt, not heard: a quarter of the range is under -30 dB
        static double levelOf(const double k) { const double x = k / 100.0; return x * x; }                 // (k / 100)^2: 0 dB at 100, +4.1 dB at 127, off at 0

        ChaosCandidate() { reset(); }
        bool prepare(const double sampleRate)
        {
            if(!(sampleRate >= 8000.0 && sampleRate <= 384000.0)) return false;
            m_sampleRate = sampleRate;
            m_controls = defaultControls();
            m_prepared = true;
            m_pitchRatio = 1.0;
            reset();
            derive();
            restart();
            m_gain = m_gainTarget; m_wx = m_wxT; m_wy = m_wyT; m_wz = m_wzT;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Machine change: restart silent and deterministic.
        void init()
        {
            reset(); m_velocity = 1.0f;
            if(m_prepared) { derive(); restart(); m_gain = m_gainTarget; m_wx = m_wxT; m_wy = m_wyT; m_wz = m_wzT; }
        }

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            if(!(raw == m_controls) || pitchRatio != m_pitchRatio) { m_controls = raw; m_pitchRatio = pitchRatio; derive(); }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        void trigger(const float velocity)
        {
            if(!m_prepared) return;
            m_velocity = std::clamp(velocity, 0.0f, 1.0f);
            restart();
            m_fade = 0.0;   // the note fades in over 2 ms
            m_phase = 0.0;
            m_active = true;
        }

        // The Monomachine chain source interface (fnaMiMmVoice.h): 16 frames at the internal level, silent when idle.
        bool renderChainBlock(float* out16)
        {
            if(!m_prepared || !m_active) { std::fill(out16, out16 + chainFrames, 0.0f); return m_prepared; }
            attractor::dispatch(m_system, [&](auto s) { renderFrames<decltype(s)::value>(out16); return 0; });
            if(!attractor::within(m_a, m_point.centre, m_point.scale, 4.0) || (m_two && !attractor::within(m_b, m_point.centre, m_point.scale, 4.0)))
            {
                restart();
                m_fade = 0.0;
                ++m_restarts;
            }
            return true;
        }

        [[nodiscard]] uint32_t restarts() const { return m_restarts; }
        [[nodiscard]] int system() const { return m_system; }
        [[nodiscard]] double frequency() const { return m_f0; }
        [[nodiscard]] const double* state() const { return m_a; }   // A, raw coordinates (the picture reads it, P10)
        [[nodiscard]] double regularity() const { return m_point.regularity; }

    private:
        void reset()
        {
            m_active = false; m_two = false; m_fade = 1.0; m_phase = 0.0; m_noise = 0x43484f53u; m_restarts = 0;
            m_dec.clear();
        }
        // The control rate: the knobs become the system, the constants, the Character columns, the weights and the note's model rate.
        void derive()
        {
            const auto k = [&](const size_t i) { return double(m_controls.words[i]) / 128.0; };
            const int system = systemOf(k(0));
            const double character = k(2), axis = k(3), drift = k(4);
            const attractor::Spec& sp = attractor::spec(system);
            const bool changed = system != m_system;
            m_system = system;
            m_point = attractor::characterAt(sp, character);
            for(int i = 0; i < 3; ++i) m_c[i] = sp.base[i];
            m_c[sp.tuned] = m_point.constant;
            // x at 0, y at 64, z at 127 exactly, a straight blend between neighbours
            if(axis <= 64.0) { const double t = axis / 64.0; m_wxT = 1.0 - t; m_wyT = t; m_wzT = 0.0; }
            else { const double t = (axis - 64.0) / 63.0; m_wxT = 0.0; m_wyT = 1.0 - t; m_wzT = t; }
            m_loop = m_wxT * m_point.loop[0] + m_wyT * m_point.loop[1] + m_wzT * m_point.loop[2];
            m_f0 = frequencyOf(noteOf(k(1)) + 12.0 * std::log2(m_pitchRatio));
            // model time per oversampled sample, the sub-steps, the step
            double dt = m_loop * m_f0 / (2.0 * m_sampleRate);
            const double hv = sp.hv;
            if(dt > double(maxSubSteps) * hv) dt = double(maxSubSteps) * hv;
            m_substeps = std::max(1, int(std::ceil(dt / hv - 1e-9)));
            m_step = dt / double(m_substeps);
            m_eps = driftOffset(drift);
            m_mix = drift / 127.0;
            m_subGain = subGainOf(k(5));
            m_noiseGain = noiseGainOf(k(6));
            m_gainTarget = outputCalibration * float(levelOf(k(7)));
            m_subInc = 0.5 * m_f0 / m_sampleRate;
            if(changed) { restart(); }
            else if((m_eps > 0.0) != m_two) { m_two = m_eps > 0.0; seedB(); }
            else if(m_two) seedB();
        }
        void seedB() { for(int i = 0; i < 3; ++i) m_b[i] = m_a[i]; m_b[0] += m_eps; }
        void restart()
        {
            for(int i = 0; i < 3; ++i) m_a[i] = m_point.start[i];
            m_two = m_eps > 0.0;
            seedB();
            m_dec.clear();
        }

        template <int S> void renderFrames(float* out)
        {
            const attractor::Point& pt = m_point;
            const double invScale[3] = {1.0 / pt.scale[0], 1.0 / pt.scale[1], 1.0 / pt.scale[2]};
            const float gainStep = (m_gainTarget - m_gain) / float(chainFrames);
            const double wxs = (m_wxT - m_wx) / double(chainFrames), wys = (m_wyT - m_wy) / double(chainFrames), wzs = (m_wzT - m_wz) / double(chainFrames);
            const double fadeInc = 1.0 / std::max(1.0, 0.002 * m_sampleRate);
            for(size_t f = 0; f < chainFrames; ++f)
            {
                double o[2];
                for(int u = 0; u < 2; ++u)
                {
                    for(int s = 0; s < m_substeps; ++s) attractor::rk4<S>(m_a, m_c, m_step);
                    if(m_two) for(int s = 0; s < m_substeps; ++s) attractor::rk4<S>(m_b, m_c, m_step);
                    const double ax = (m_a[0] - pt.centre[0]) * invScale[0], ay = (m_a[1] - pt.centre[1]) * invScale[1], az = (m_a[2] - pt.centre[2]) * invScale[2];
                    double y = m_wx * ax + m_wy * ay + m_wz * az;
                    if(m_two)
                    {
                        const double d = 0.5 * (m_wx * (m_b[0] - m_a[0]) * invScale[0] + m_wy * (m_b[1] - m_a[1]) * invScale[1] + m_wz * (m_b[2] - m_a[2]) * invScale[2]);
                        y += m_mix * (d - y);
                    }
                    o[u] = y;
                }
                m_wx += wxs; m_wy += wys; m_wz += wzs;
                double y = m_dec.push(o[0], o[1]);
                // the sub: a sine an octave down from the note
                m_phase += m_subInc; if(m_phase >= 1.0) m_phase -= 1.0;
                y += m_subGain * std::sin(6.283185307179586 * m_phase);
                // the noise: white, own xorshift
                m_noise ^= m_noise << 13; m_noise ^= m_noise >> 17; m_noise ^= m_noise << 5;
                y += m_noiseGain * (double(int32_t(m_noise)) * (1.0 / 2147483648.0));
                if(m_fade < 1.0) { m_fade = std::min(1.0, m_fade + fadeInc); y *= m_fade; }
                m_gain += gainStep;
                const float v = float(std::clamp(y, -2.0, 2.0)) * m_gain * m_velocity;
                out[f] = v;
            }
            m_wx = m_wxT; m_wy = m_wyT; m_wz = m_wzT; m_gain = m_gainTarget;
        }

        Raw m_controls = defaultControls();
        attractor::Point m_point{};
        circuit::HalfBand m_dec;
        double m_a[3] = {}, m_b[3] = {}, m_c[3] = {};
        double m_sampleRate = 44100.0, m_pitchRatio = 1.0, m_f0 = 261.6, m_loop = 1.0, m_step = 0.001, m_eps = 0.0, m_mix = 0.0;
        double m_subGain = 0.0, m_noiseGain = 0.0, m_subInc = 0.0, m_phase = 0.0, m_fade = 1.0;
        double m_wx = 1.0, m_wy = 0.0, m_wz = 0.0, m_wxT = 1.0, m_wyT = 0.0, m_wzT = 0.0;
        float m_gain = 0.0f, m_gainTarget = 0.0f, m_velocity = 1.0f;
        uint32_t m_noise = 0x43484f53u, m_restarts = 0;
        int m_system = 0, m_substeps = 1;
        bool m_prepared = false, m_active = false, m_two = false;
    };
}
