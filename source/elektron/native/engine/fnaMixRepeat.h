#pragma once
// Repeat: a beat repeat / stutter, an insert kind (id 49, key "ins-repeat") for buses and tracks. Our own code (docs/PROVENANCE.md "Pitch, Grain Delay, Repeat, Shimmer").
//   input -> a capture ring of 4 s (one bar at 60 BPM; at slower tempos Length clamps) that is written while the effect waits. A trigger lands on a grid line of the song:
//   the slice (the last `Length` of sound before that line) then loops from its start, so every repeat starts on the grid. Each pass multiplies the level by `Decay`, shifts
//   the read speed by `Drift` semitones per pass (2^(Drift x pass / 12); the pass keeps its length, the slice wraps), and `Gate` cuts each repeat to that fraction of its
//   length. After `Repeats` passes, or when `On` drops, the loop releases to the dry sound with a 5 ms crossfade (the entry is the same 5 ms crossfade; the edges of a pass
//   and of a gated repeat are 1.5 ms smoothstep ramps, so nothing clicks).
//   * The grid comes from MixProcessor::setTempo (BPM) and setBeat (the song position in beats, once per graph block, passed by the session from the sequencer's step counter;
//     between calls the processor advances it itself). Length is a fraction of a bar of four beats (1/32 .. 1 bar). A trigger waits for the next grid line of min(Length, a 16th
//     note); Trigger Manual fires once per switching On, "Every 1 / 2 / 4 bars" at each bar line that is a multiple, Chance rolls the own xorshift PRNG (fixed seed) at every bar line.
//   * The slice must have been captured: a trigger that finds fewer than `Length` frames written since the effect woke or released waits for the next grid line.
//   * On = 0 and nothing playing is neutral: the slot skips it bit for bit. While On the processor reports an active tail (so the ring keeps being written from a silent bus).
//   * Gain staging: linear, so it is not wrapped in LevelAligned. process() has no libm, no allocation, no lock; pass-rate maths (exp2, pow) once per pass.
//   * Memory: 4 s x 2 channels x 4 bytes + 8 frames = 1,411,264 bytes at 44.1 kHz, 1,536,064 at 48 kHz, 3,072,064 at 96 kHz (all in prepare).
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
        inline constexpr uint16_t kindInsertRepeat = 49;

        enum RepeatParam : uint16_t { repeatLength = 0, repeatOn = 1, repeatDecay = 2, repeatDrift = 3, repeatGate = 4, repeatTrigger = 5, repeatChance = 6, repeatRepeats = 7 };

        inline constexpr std::array<ParamSpec, 8> repeatParams{{
            {repeatLength,  "length",  0,   5,   2,   0.0f,  ParamSpec::Step},   // 1/32 1/16 1/8 1/4 1/2 1 bar
            {repeatOn,      "on",      0,   1,   0,   0.0f,  ParamSpec::Step},
            {repeatDecay,   "decay",   0,   100, 100, 6.0f,  ParamSpec::Lin},
            {repeatDrift,   "drift",   -12, 12,  0,   6.0f,  ParamSpec::Lin},
            {repeatGate,    "gate",    10,  100, 100, 6.0f,  ParamSpec::Lin},
            {repeatTrigger, "trigger", 0,   4,   0,   0.0f,  ParamSpec::Step},   // Manual, every bar, every 2, every 4, Chance
            {repeatChance,  "chance",  0,   100, 50,  6.0f,  ParamSpec::Lin},
            {repeatRepeats, "repeats", 1,   32,  32,  0.0f,  ParamSpec::Lin},
        }};

        class RepeatProcessor final : public MixProcessor
        {
        public:
            static constexpr double ringSeconds = 4.0, fadeSeconds = 0.005, edgeSeconds = 0.0015, beatsPerBar = 4.0;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_cap = size_t(std::ceil(rate * ringSeconds)) + 8;
                m_ring[0].assign(m_cap, 0.0f); m_ring[1].assign(m_cap, 0.0f);
                m_fade = std::max<uint32_t>(1, uint32_t(std::ceil(rate * fadeSeconds)));
                m_edge = std::max<uint32_t>(1, uint32_t(std::ceil(rate * edgeSeconds)));
                setTempo(m_bpm);
                reset();
                return true;
            }
            void reset() override
            {
                m_state = State::Idle; m_wpos = 0; m_valid = 0; m_wet = 0.0f; m_manualArm = m_on && m_trigger == 0;
                m_quietWritten = m_cap; m_sliceLoud = false;
                m_rng = 0x9E3779B9u;
            }
            void setTempo(const double bpm) override
            {
                if(!std::isfinite(bpm) || bpm <= 0.0 || m_rate <= 0.0) return;
                m_bpm = std::clamp(bpm, 20.0, 400.0);
                m_bpf = m_bpm / (60.0 * m_rate);
            }
            // The song position in beats at the first frame of the next block (control rate); between calls the processor advances it by the tempo.
            void setBeat(const double beats) override { if(std::isfinite(beats)) m_beat = beats; }

            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                    case repeatLength:  m_lengthIdx = std::clamp(int(std::lround(value)), 0, 5); break;
                    case repeatOn:
                    {
                        const bool on = value >= 0.5f;
                        if(on && !m_on) { m_valid = 0; m_manualArm = m_trigger == 0; }
                        if(!on) m_manualArm = false;
                        m_on = on;
                        break;
                    }
                    case repeatDecay:   m_decay = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case repeatDrift:   m_drift = std::clamp(value, -12.0f, 12.0f); break;
                    case repeatGate:    m_gate = std::clamp(value, 10.0f, 100.0f) * 0.01f; break;
                    case repeatTrigger: m_trigger = std::clamp(int(std::lround(value)), 0, 4); if(m_on && m_trigger == 0) m_manualArm = true; break;
                    case repeatChance:  m_chance = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                    case repeatRepeats: m_repeats = std::clamp(int(std::lround(value)), 1, 32); break;
                    default: return;
                }
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_ring[0].empty()) return;
                if(neutral()) { m_beat += m_bpf * double(n); return; }
                if(!m_on && m_state == State::Repeating) m_state = State::Releasing;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double before = m_beat;
                    m_beat += m_bpf;
                    float dryL = l[i], dryR = r[i];
                    if(!(std::fabs(dryL) <= 1e30f)) dryL = 0.0f;
                    if(!(std::fabs(dryR) <= 1e30f)) dryR = 0.0f;
                    if(m_state == State::Idle)
                    {
                        if(m_on && gridReady(before, m_beat)) engage();
                        if(m_state == State::Idle)
                        {
                            m_ring[0][m_wpos] = dryL; m_ring[1][m_wpos] = dryR;
                            if(std::max(std::fabs(dryL), std::fabs(dryR)) >= restFloorMix) m_quietWritten = 0; else if(m_quietWritten < m_cap) ++m_quietWritten;
                            if(++m_wpos == m_cap) m_wpos = 0;
                            if(m_valid < m_cap) ++m_valid;
                            l[i] = dryL; r[i] = dryR;
                            continue;
                        }
                    }
                    // a pass of the loop
                    float loopL, loopR;
                    readLoop(loopL, loopR);
                    float env = 1.0f;
                    const uint32_t pf = m_passFrame, gateFrames = m_gateFrames;
                    if(pf >= gateFrames) env = 0.0f;
                    else
                    {
                        const uint32_t edge = std::min(m_edge, std::max<uint32_t>(1, gateFrames / 2));
                        if(pf < edge) env = ramp(float(pf) / float(edge));
                        else if(gateFrames - pf <= edge) env = ramp(float(gateFrames - pf) / float(edge));
                    }
                    loopL *= m_passGain * env; loopR *= m_passGain * env;
                    if(m_state == State::Releasing) { m_wet -= 1.0f / float(m_fade); if(m_wet <= 0.0f) { m_wet = 0.0f; m_state = State::Idle; m_valid = 0; m_manualArm = false; } }
                    else if(m_wet < 1.0f) { m_wet += 1.0f / float(m_fade); if(m_wet > 1.0f) m_wet = 1.0f; }
                    l[i] = dryL + (loopL - dryL) * m_wet;
                    r[i] = dryR + (loopR - dryR) * m_wet;
                    advancePass();
                }
            }

            [[nodiscard]] bool tailActive() const override { return m_on || m_state != State::Idle; }
            [[nodiscard]] bool neutral() const override { return !m_on && m_state == State::Idle; }
            // Stored sound that can still come out (a track with it stays awake, MixGraph::trackTail): On and waiting while the ring has held sound above the
            // floor within its length, or looping a slice that held sound. A ring or slice of silence is not pending, so an idle Repeat lets its track rest.
            [[nodiscard]] bool pending() const override { return m_state == State::Idle ? (m_on && m_quietWritten < m_cap) : m_sliceLoud; }
            [[nodiscard]] bool repeating() const { return m_state != State::Idle; }
            [[nodiscard]] uint32_t sliceFrames() const { return m_len; }
            [[nodiscard]] size_t memoryBytes() const { return (m_ring[0].size() + m_ring[1].size()) * sizeof(float); }

        private:
            enum class State : uint8_t { Idle, Repeating, Releasing };
            size_t m_quietWritten = 0;   // frames written into the ring since the last one above mix::restFloorMix (saturates at m_cap)
            bool m_sliceLoud = false;    // the looped slice held sound above the floor

            static float ramp(const float t) { return t * t * (3.0f - 2.0f * t); }
            double sliceBeats() const { return beatsPerBar * (1.0 / 32.0) * double(1 << m_lengthIdx); }
            float rnd() { m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5; return float(m_rng >> 8) * (1.0f / 16777216.0f); }
            uint32_t lengthFrames() const
            {
                const double frames = sliceBeats() * 60.0 / m_bpm * m_rate;
                return uint32_t(std::clamp(std::llround(frames), 8ll, std::llround(double(m_cap - 8))));
            }
            static bool crossed(const double a, const double b, const double grid) { return std::floor(b / grid) != std::floor(a / grid); }
            // is this frame a grid line the current trigger fires on, with the slice captured
            bool gridReady(const double a, const double b)
            {
                bool line = false;
                switch(m_trigger)
                {
                    case 0: line = m_manualArm && crossed(a, b, std::min(sliceBeats(), 0.25)); break;
                    case 1: line = crossed(a, b, beatsPerBar); break;
                    case 2: line = crossed(a, b, 2.0 * beatsPerBar) ; break;
                    case 3: line = crossed(a, b, 4.0 * beatsPerBar); break;
                    default: line = crossed(a, b, beatsPerBar) && rnd() < m_chance; break;
                }
                return line && m_valid >= lengthFrames();
            }
            void engage()
            {
                m_len = lengthFrames();
                m_sliceStart = (m_wpos + m_cap - m_len) % m_cap;
                m_state = State::Repeating; m_manualArm = false;
                m_sliceLoud = m_quietWritten < m_len;   // the slice is the last m_len frames written
                m_pass = 0; m_passGain = 1.0f; m_speed = 1.0; m_pos = 0.0; m_passFrame = 0; m_wet = 0.0f;
                m_gateFrames = std::max<uint32_t>(1, uint32_t(std::lround(double(m_len) * double(m_gate))));
            }
            void readLoop(float& outL, float& outR) const
            {
                size_t i0 = size_t(m_pos);
                const float f = float(m_pos - double(i0));
                size_t i1 = i0 + 1; if(i1 >= m_len) i1 = 0;
                const size_t a = (m_sliceStart + i0) % m_cap, b = (m_sliceStart + i1) % m_cap;
                outL = m_ring[0][a] + (m_ring[0][b] - m_ring[0][a]) * f;
                outR = m_ring[1][a] + (m_ring[1][b] - m_ring[1][a]) * f;
            }
            void advancePass()
            {
                m_pos += m_speed;
                while(m_pos >= double(m_len)) m_pos -= double(m_len);
                if(++m_passFrame < m_len) return;
                m_passFrame = 0; m_pos = 0.0; ++m_pass;
                m_passGain *= m_decay;
                m_speed = std::exp2(double(m_drift) * double(m_pass) / 12.0);
                if(m_state == State::Repeating && m_pass >= m_repeats) m_state = State::Releasing;
            }

            double m_rate = 44100.0, m_bpm = 120.0, m_bpf = 120.0 / (60.0 * 44100.0), m_beat = 0.0;
            std::vector<float> m_ring[2];
            size_t m_cap = 0, m_wpos = 0, m_valid = 0, m_sliceStart = 0;
            uint32_t m_fade = 221, m_edge = 67, m_len = 1, m_passFrame = 0, m_gateFrames = 1;
            int m_pass = 0, m_lengthIdx = 2, m_trigger = 0, m_repeats = 32;
            double m_pos = 0.0, m_speed = 1.0;
            float m_passGain = 1.0f, m_wet = 0.0f, m_decay = 1.0f, m_drift = 0.0f, m_gate = 1.0f, m_chance = 0.5f;
            uint32_t m_rng = 0x9E3779B9u;
            State m_state = State::Idle;
            bool m_on = false, m_manualArm = false;
        };
    }
}
