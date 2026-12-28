#pragma once
// Our port of the Airwindows TapeDelay2 as the Tape Echo return kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M28). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Same signal path as upstream's double path: a tape loop of 88200 slots per channel. The head moves backwards through it at a "speed" of
// slots per step and writes a straight line between each sample and the next into every slot it passes, so the echo time is one trip round
// the loop, 88200 / speed steps (2 s at speed 1, 77 ms at speed 26 at 44.1 kHz). The regen path is a band pass biquad before the write; the
// read goes through a second band pass (Q x 1.618). The flutter makes the speed wander with a sine whose phase advances with the input
// energy. Above 44.1 kHz the loop runs every 2nd to 4th sample and the output steps through a short average of references.
// Port changes: Dry/Wet is fixed at fully wet (the return has its own fader and the slot Mix); the dither and the tiny-noise denormal lines are
// gone; the loop is one allocation made in prepare() (it does not depend on the sample rate); the flutter's sine is our own polynomial
// (no libm per sample); filter coefficients (tan, pow) are made when a knob moves, never per sample.
// Regen: upstream's feedback is Regen squared with no limit, so Regen 100 % rings for ever (the band pass peak is 1). Here the feedback is
// 0.95 x Regen squared: the loop gain stays below 0.95 and the tail always ends.
// Time: upstream's knob is the tape speed (up = shorter). Time here is its reverse, 0 % = 77 ms, 100 % = 2 s at 44.1 kHz (A = 1 - Time).
// A change of Time (or Sync, or the tempo) changes the speed at once: the head does not jump, so there is no click; what is already on
// the tape is read at the new speed, so the echoes bend in pitch like a real tape machine (upstream behaviour, no extra glide).
// Sync: 0 = free (the Time knob), 1..7 = a note length (1/16, 1/8, 1/8 dotted, 1/4, 1/4 dotted, 1/2, 1 bar) at the session tempo. It sets the
// same speed the Time knob would, from setTempo() (control rate), so the render loop is unchanged. A note longer than the tape (2 s) is
// halved until it fits, a shorter one doubled (always within a factor of 26), so it stays on the beat. The flutter's mean speed gain is
// divided out so the echo lands on the beat.
// Knobs, plain names (upstream names in brackets): Time [Time, reversed], Regen [Regen], Flutter [Flutter], Freq [Freq], Reso [Reso], Sync.
// The ids put Regen at 1 as in Plate and Freq at 3 as in the modulation returns, so the host's name lookup never gives a name two meanings.
#include "fnaAwToTape9.h"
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
        inline constexpr uint16_t kindTapeEcho = 25;

        enum TapeEchoParam : uint16_t { tapeTime = 0, tapeRegen = 1, tapeFlutter = 2, tapeFreq = 3, tapeReso = 4, tapeSync = 5 };

        inline constexpr std::array<ParamSpec, 6> tapeEchoParams{{
            {tapeTime,    "time",    0, 100, 30, 6.0f, ParamSpec::Lin},
            {tapeRegen,   "regen",   0, 100, 40, 6.0f, ParamSpec::Lin},
            {tapeFlutter, "flutter", 0, 100, 15, 6.0f, ParamSpec::Lin},
            {tapeFreq,    "freq",    0, 100, 50, 6.0f, ParamSpec::Lin},
            {tapeReso,    "reso",    0, 100, 0,  6.0f, ParamSpec::Lin},
            {tapeSync,    "sync",    0, 7,   0,  0.0f, ParamSpec::Step},
        }};

        // Sync 1..7 in quarter notes: 1/16, 1/8, 1/8 dotted, 1/4, 1/4 dotted, 1/2, 1 bar.
        inline constexpr std::array<double, 8> tapeSyncBeats{{0.0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 4.0}};

        class TapeEchoReturn final : public MixProcessor
        {
        public:
            static constexpr int loopLength = 88200, loopStorage = 88211;   // upstream's array size; the head can land on slot 88200 once

            // Memory of one instance in bytes (all of it allocated in prepare()).
            static size_t memoryBytes() { return 2 * size_t(loopStorage) * sizeof(double); }

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_mem.assign(2 * size_t(loopStorage), 0.0);
                for(int ch = 0; ch < 2; ++ch) m_ch[ch].buf = m_mem.data() + size_t(ch) * loopStorage;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                std::fill(m_mem.begin(), m_mem.end(), 0.0);
                for(auto& c : m_ch)
                {
                    c.prev = 0.0; c.delay = 0.0; c.sweep = 0.0;
                    for(auto& v : c.regen) v = 0.0;
                    for(auto& v : c.out) v = 0.0;
                    for(auto& v : c.ref) v = 0.0;
                }
                m_cycle = 0;
                m_quiet = 0;
                m_asleep = true;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= tapeEchoParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, tapeEchoParams[id].min, tapeEchoParams[id].max);
                if(id == tapeSync) m_values[id] = std::round(m_values[id]);
                design();
            }

            // The session tempo in quarter notes per minute (control rate). Only a synced echo changes.
            void setTempo(const double bpm) override
            {
                if(!(bpm >= 20.0 && bpm <= 999.0) || bpm == m_bpm) return;
                m_bpm = bpm;
                if(m_values[tapeSync] > 0.0f) design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                float inPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    if(!(std::fabs(l[i]) <= 1e30f)) l[i] = 0.0f;
                    if(!(std::fabs(r[i]) <= 1e30f)) r[i] = 0.0f;
                    inPeak = std::max(inPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                }
                const bool loud = inPeak > 1e-9f;
                if(m_asleep)
                {
                    if(!loud) { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }
                    m_asleep = false;
                }
                m_quiet = loud ? 0 : m_quiet;
                run(l, r, n);
                float outPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i) outPeak = std::max(outPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                if(!(outPeak <= 1e30f)) { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }   // cannot happen with finite input; recover anyway
                if(outPeak > 1e-7f) m_quiet = 0; else if(!loud) m_quiet += n;
                if(m_quiet >= m_window) reset();   // a whole trip round the tape below -140 dB: asleep, memory cleared
            }

            [[nodiscard]] bool tailActive() const override { return !m_asleep; }
            [[nodiscard]] bool pending() const override { return !m_asleep; }   // a long echo leaves gaps of silence: awake until it has fallen asleep (bounded)

            // The echo time the current settings give, in seconds (the flutter's mean excluded): for the tests and the UI text.
            [[nodiscard]] double echoSeconds() const { return double(loopLength) * m_cycleEnd / (m_rate * m_baseSpeed * (1.0 + m_flutterGain)); }

        private:
            struct Channel
            {
                double* buf = nullptr;
                double prev = 0.0, delay = 0.0, sweep = 0.0;
                double regen[2] = {0.0, 0.0}, out[2] = {0.0, 0.0};   // the two state words of each band pass
                double ref[9] = {};   // 0..4 references of one cycle, 5..7 the averaging poles
            };

            // sin for 0 <= x <= 2 pi.
            static double sine(const double x) { return toTapeSin(x); }

            // Band pass coefficients as upstream: [0] gain, [1] -gain, [2] and [3] the feedback terms.
            static void band(const double freq, const double q, double* c)
            {
                const double k = std::tan(3.14159265358979323846 * freq);
                const double norm = 1.0 / (1.0 + k / q + k * k);
                c[0] = k / q * norm;
                c[1] = -c[0];
                c[2] = 2.0 * (k * k - 1.0) * norm;
                c[3] = (1.0 - k / q + k * k) * norm;
            }

            void design()
            {
                const double scale = m_rate / 44100.0;
                m_cycleEnd = std::clamp(int(std::floor(scale)), 1, 4);
                if(m_cycle > m_cycleEnd - 1) m_cycle = m_cycleEnd - 1;
                const double a = 1.0 - double(m_values[tapeTime]) * 0.01, b = double(m_values[tapeRegen]) * 0.01;
                const double c = double(m_values[tapeFreq]) * 0.01, d = double(m_values[tapeReso]) * 0.01, e = double(m_values[tapeFlutter]) * 0.01;
                m_feedback = b * b * 0.95;
                const double freq = std::pow(c, 3) * 0.4 + 0.0001, q = d * d + 0.01;
                band(freq, q, m_regenBand);
                band(freq, q * 1.618033988749894848204586, m_outBand);
                m_flutterGain = std::pow(e, 5) * (freq * 0.09 + 0.025);   // vibSpeed = baseSpeed x this; its sine term averages 1
                const int sync = int(m_values[tapeSync]);
                if(sync > 0)
                {
                    // seconds per trip at speed s: loopLength x cycleEnd / (rate x s)
                    const double perSpeed = double(loopLength) * m_cycleEnd / m_rate;
                    const double longest = perSpeed / 1.0, shortest = perSpeed / 26.0;
                    double seconds = 60.0 / m_bpm * tapeSyncBeats[size_t(sync)];
                    for(int i = 0; i < 12 && seconds > longest; ++i) seconds *= 0.5;
                    for(int i = 0; i < 12 && seconds < shortest; ++i) seconds *= 2.0;
                    m_baseSpeed = perSpeed / seconds / (1.0 + m_flutterGain);
                }
                else m_baseSpeed = std::pow(a, 4) * 25.0 + 1.0;
                m_flutter = m_flutterGain * m_baseSpeed;
                // One trip round the tape at the slowest speed, plus the filters' ring.
                const uint32_t window = uint32_t(std::min(double(loopLength) * m_cycleEnd / std::max(0.25, m_baseSpeed) + 4000.0, 4.0e6));
                if(window > m_window) m_quiet = 0;
                m_window = window;
            }

            // One step of the tape for one channel: write the line to the slots the head passes, read the slot it lands on.
            double step(Channel& c, const double input, const double speed) const
            {
                int pos = int(c.delay);
                double sample = input + c.buf[pos] * m_feedback;
                double t = sample * m_regenBand[0] + c.regen[0];
                c.regen[0] = -(t * m_regenBand[2]) + c.regen[1];
                c.regen[1] = sample * m_regenBand[1] - t * m_regenBand[3];
                sample = t;

                c.delay -= speed; if(c.delay < 0) c.delay += double(loopLength);
                const double increment = (sample - c.prev) / speed;
                const int land = int(c.delay);
                c.buf[pos] = c.prev;
                // The slots from pos down to land (exclusive), wrapping at 0: slot k of the run holds prev + k x increment (upstream adds the increment slot by slot;
                // the product is the same line without the serial add chain, so the loops vectorise).
                const double start = c.prev;
                const int first = pos > land ? pos - land : pos < land ? pos + 1 : 0;
                double* out = c.buf + pos;
                for(int k = 0; k < first; ++k) out[-k] = start + double(k) * increment;
                if(pos < land)
                {
                    const int rest = loopLength - 1 - land;
                    out = c.buf + (loopLength - 1);
                    for(int k = 0; k < rest; ++k) out[-k] = start + double(first + k) * increment;
                }
                c.prev = sample;
                const double heard = c.buf[land];
                t = heard * m_outBand[0] + c.out[0];
                c.out[0] = -(t * m_outBand[2]) + c.out[1];
                c.out[1] = heard * m_outBand[1] - t * m_outBand[3];
                return t;
            }

            void run(float* l, float* r, const uint32_t n)
            {
                const int end = m_cycleEnd;
                for(uint32_t f = 0; f < n; ++f)
                {
                    const double in[2] = {double(l[f]), double(r[f])};
                    double out[2];
                    ++m_cycle;
                    if(m_cycle == end)
                    {
                        for(int ch = 0; ch < 2; ++ch)
                        {
                            Channel& c = m_ch[ch];
                            const double speed = m_baseSpeed + m_flutter * (sine(c.sweep) + 1.0);
                            c.sweep += 0.05 * in[ch] * in[ch]; if(c.sweep > 6.283185307179586) c.sweep -= 6.283185307179586;
                            const double echoed = step(c, in[ch], speed);
                            double* ref = c.ref;
                            if(end == 4)
                            {
                                ref[0] = ref[4]; ref[2] = (ref[0] + echoed) / 2; ref[1] = (ref[0] + ref[2]) / 2; ref[3] = (ref[2] + echoed) / 2; ref[4] = echoed;
                            }
                            else if(end == 3)
                            {
                                ref[0] = ref[3]; ref[2] = (ref[0] + ref[0] + echoed) / 3; ref[1] = (ref[0] + echoed + echoed) / 3; ref[3] = echoed;
                            }
                            else if(end == 2)
                            {
                                ref[0] = ref[2]; ref[1] = (ref[0] + echoed) / 2; ref[2] = echoed;
                            }
                            else ref[0] = echoed;
                        }
                        m_cycle = 0;
                    }
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        Channel& c = m_ch[ch];
                        double v = c.ref[m_cycle];
                        // multi-pole average of the references (upstream's switch falls through from 4 to 2)
                        for(int pole = end; pole >= 2; --pole)
                        {
                            const double held = v;
                            v = (v + c.ref[pole + 3]) * 0.5;
                            c.ref[pole + 3] = held;
                        }
                        out[ch] = v;
                    }
                    l[f] = float(out[0]);
                    r[f] = float(out[1]);
                }
                // Flush what a decaying tail leaves behind.
                for(auto& c : m_ch)
                {
                    for(auto& v : c.regen) if(std::fabs(v) < 1e-30) v = 0.0;
                    for(auto& v : c.out) if(std::fabs(v) < 1e-30) v = 0.0;
                    for(auto& v : c.ref) if(std::fabs(v) < 1e-30) v = 0.0;
                    if(std::fabs(c.prev) < 1e-30) c.prev = 0.0;
                }
            }

            double m_rate = 44100.0, m_bpm = 120.0;
            std::array<float, 6> m_values{tapeEchoParams[0].def, tapeEchoParams[1].def, tapeEchoParams[2].def, tapeEchoParams[3].def, tapeEchoParams[4].def, tapeEchoParams[5].def};
            std::vector<double> m_mem;
            Channel m_ch[2];
            int m_cycle = 0, m_cycleEnd = 1;
            double m_regenBand[4] = {}, m_outBand[4] = {};
            double m_feedback = 0.0, m_baseSpeed = 1.0, m_flutter = 0.0, m_flutterGain = 0.0;
            uint32_t m_window = 0, m_quiet = 0;
            bool m_asleep = true;
        };
    }
}
