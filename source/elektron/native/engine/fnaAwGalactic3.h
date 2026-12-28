#pragma once
// Our port of the Airwindows Galactic3 reverb as the Space return kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M26). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Same signal path as upstream's double path: a 257-sample predelay read at a slowly wandering offset (vibrato), a one-pole low pass, a bezier
// down-sampler ("Derez"), three stages of four delay lines each joined by a 4x4 +-1 matrix (the last stage fed back into the first, crossed
// between the channels), the bezier reconstruction and a second one-pole low pass.
// Port changes: Dry/Wet is fixed at fully wet (the return has its own fader and the slot Mix); the dither and the tiny-noise denormal lines are
// gone (the xorshift step stays, so the vibrato wander draws the same sequence as upstream from the same seed); the generator starts from fixed
// seeds (upstream draws them from rand()) and a reset restores them, so native and WASM render the same; the per-sample sin of the vibrato
// is a rotation advanced per sample and re-synced from our own polynomial at each call (no libm per sample); the delay buffers are one
// allocation made in prepare() at the size the largest Size needs (they do not depend on the sample rate); the return goes to sleep (state
// cleared, process() a cheap silence) after its input and output have been quiet for a whole trip round the loop.
// Knobs, plain names (upstream names in brackets): Decay [Replace, reversed: 0 % = A 1, 100 % = A 0.1, so the loop gain stays below 0.95 and the
// tail always ends], Brightness [Brightns], Detune, Lo-fi [Derez: D = 1 - 0.9 * Lo-fi], Size [Bigness].
#include "fnaAwGlideRing.h"
#include "fnaAwToTape9.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindSpace = 23;

        enum SpaceParam : uint16_t { spaceDecay = 0, spaceBrightness = 1, spaceDetune = 2, spaceLofi = 3, spaceSize = 4 };

        inline constexpr std::array<ParamSpec, 5> spaceParams{{
            {spaceDecay,      "decay",      0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceBrightness, "brightness", 0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceDetune,     "detune",     0, 100, 50, 6.0f, ParamSpec::Lin},
            {spaceLofi,       "lofi",       0, 100, 0,  6.0f, ParamSpec::Lin},
            {spaceSize,       "size",       0, 100, 70, 6.0f, ParamSpec::Lin},
        }};

        class SpaceReturn final : public MixProcessor
        {
        public:
            // The lines in upstream order: stage 1 I J K L, stage 2 A B C D, stage 3 E F G H (base length at Size 1.0).
            static constexpr std::array<int, 12> baseLength{{3407, 1823, 859, 331, 4801, 2909, 1153, 461, 7607, 4217, 2269, 1597}};
            static constexpr double maxSize = 1.77 + 0.1;   // Size 100 %
            static constexpr int predelayLength = 257;

            // Memory of one instance in bytes (all of it allocated in prepare()).
            static size_t memoryBytes()
            {
                size_t doubles = size_t(predelayLength);
                for(const int base : baseLength) doubles += capacityOf(base);
                return doubles * 2 * sizeof(double);
            }

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                size_t total = 0;
                for(size_t i = 0; i < 12; ++i) total += capacityOf(baseLength[i]);
                total += size_t(predelayLength);
                m_mem.assign(total * 2, 0.0);
                size_t at = 0;
                for(int ch = 0; ch < 2; ++ch)
                {
                    for(size_t i = 0; i < 12; ++i) { m_line[i].buf[ch] = m_mem.data() + at; m_line[i].ring.cap = int(capacityOf(baseLength[i])); at += capacityOf(baseLength[i]); }
                    m_pre[ch] = m_mem.data() + at; at += size_t(predelayLength);
                }
                design();
                reset();
                return true;
            }

            void reset() override
            {
                std::fill(m_mem.begin(), m_mem.end(), 0.0);
                for(auto& line : m_line) line.ring.clear();
                m_countM = 1;
                m_vib = 3.0;
                m_oldfpd = 429496.7295;
                m_rotS = 0.0; m_rotC = 1.0; m_rotSd = 0.0; m_rotCd = 1.0;
                for(auto& c : m_iirA) c = 0.0;
                for(auto& c : m_iirB) c = 0.0;
                for(auto& ch : m_feedback) for(auto& v : ch) v = 0.0;
                for(auto& v : m_bez) v = 0.0;
                m_cycle = 1.0;
                m_fpd[0] = 0x1badc0deu; m_fpd[1] = 0x2f6e2b11u;
                m_quiet = 0;
                m_asleep = true;
                rotation();
                rotationStep();
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= spaceParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, spaceParams[id].min, spaceParams[id].max);
                design();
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
                for(uint32_t base = 0; base < n; base += 32)
                {
                    const uint32_t count = std::min<uint32_t>(32, n - base);
                    rotation();
                    run(l + base, r + base, count);
                }
                float outPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i) outPeak = std::max(outPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                if(!(outPeak <= 1e30f)) { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }   // cannot happen with finite input; recover anyway
                if(outPeak > 1e-7f) m_quiet = 0; else if(!loud) m_quiet += n;
                if(m_quiet >= m_window) reset();   // a whole trip round the loop below -140 dB: asleep, memory cleared
            }

            [[nodiscard]] bool tailActive() const override { return !m_asleep; }

        private:
            struct Line { double* buf[2] = {nullptr, nullptr}; GlideRing ring; };

            static size_t capacityOf(const int base) { return size_t(double(base) * (maxSize + 1e-4)) + 3; }

            static double tapeSin(const double x) { return toTapeSin(x); }

            // The vibrato's sine and cosine are advanced by a rotation per sample; each call starts from the polynomial again.
            void rotation()
            {
                m_rotS = tapeSin(m_vib);
                m_rotC = tapeSin(m_vib + 1.5707963267948966);
            }
            void rotationStep()
            {
                const double delta = m_oldfpd * m_drift;
                if(delta <= 6.283185307179586) { m_rotSd = tapeSin(delta); m_rotCd = tapeSin(delta + 1.5707963267948966); }
                else { m_rotSd = 0.0; m_rotCd = 1.0; }   // the next sample wraps anyway
            }

            void design()
            {
                const double scale = m_rate / 44100.0;
                const double a = 1.0 - 0.9 * double(m_values[spaceDecay]) * 0.01, b = double(m_values[spaceBrightness]) * 0.01, c = double(m_values[spaceDetune]) * 0.01;
                const double d = 1.0 - 0.9 * double(m_values[spaceLofi]) * 0.01, e = double(m_values[spaceSize]) * 0.01;
                m_regen = 0.0625 + ((1.0 - a) * 0.0625);
                m_attenuate = (1.0 - (m_regen / 0.125)) * 1.333;
                const double lp = 1.00001 - (1.0 - b);
                m_lowpass = lp * lp / std::sqrt(scale);
                m_drift = c * c * c * 0.001;
                double derez = d / scale;
                if(derez < 0.0005) derez = 0.0005;
                if(derez > 1.0) derez = 1.0;
                m_derez = 1.0 / double(int(1.0 / derez));
                const double size = (e * 1.77) + 0.1;
                for(size_t i = 0; i < 12; ++i)
                {
                    m_line[i].ring.setTarget(int(double(baseLength[i]) * size));
                    if(m_asleep) m_line[i].ring.snap();   // nothing to hear yet: no glide
                }
                // One trip round the loop: stage 1 + stage 2 + stage 3 longest lines, in ticks of the down-sampled rate, plus the predelay.
                const double trip = double(m_line[0].ring.target + m_line[4].ring.target + m_line[8].ring.target + 12) / m_derez + 600.0;
                m_window = uint32_t(std::min(trip, 4.0e6));
                rotationStep();
            }

            void run(float* xl, float* xr, const uint32_t count)
            {
                const double regen = m_regen, attenuate = m_attenuate, lowpass = m_lowpass, keep = 1.0 - lowpass, derez = m_derez;
                constexpr int delayM = predelayLength - 1;
                for(uint32_t f = 0; f < count; ++f)
                {
                    const double in[2] = {double(xl[f]), double(xr[f])};

                    m_vib += m_oldfpd * m_drift;
                    if(m_vib > 6.283185307179586)
                    {
                        m_vib = 0.0;
                        m_oldfpd = 0.4294967295 + (m_fpd[0] * 0.0000000000618);
                        m_rotS = 0.0; m_rotC = 1.0;
                        rotationStep();
                    }
                    else
                    {
                        const double s = m_rotS * m_rotCd + m_rotC * m_rotSd, c = m_rotC * m_rotCd - m_rotS * m_rotSd;
                        m_rotS = s; m_rotC = c;
                    }

                    m_pre[0][m_countM] = in[0] * attenuate;
                    m_pre[1][m_countM] = in[1] * attenuate;
                    ++m_countM; if(m_countM > delayM) m_countM = 0;

                    const double offset[2] = {(m_rotS + 1.0) * 127.0, (m_rotC + 1.0) * 127.0};
                    double sig[2];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const int whole = int(offset[ch]);
                        const double frac = offset[ch] - double(whole);
                        int first = m_countM + whole; if(first > delayM) first -= delayM + 1;
                        int second = m_countM + whole + 1; if(second > delayM) second -= delayM + 1;
                        sig[ch] = m_pre[ch][first] * (1.0 - frac) + m_pre[ch][second] * frac;
                        m_iirA[ch] = (m_iirA[ch] * keep) + (sig[ch] * lowpass);
                        sig[ch] = m_iirA[ch];
                    }

                    m_cycle += derez;
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        m_bez[bezSamp + ch] += (sig[ch] + m_bez[bezIn + ch]) * derez;
                        m_bez[bezIn + ch] = sig[ch];
                    }
                    if(m_cycle > 1.0)
                    {
                        m_cycle = 0.0;
                        step(regen);
                    }
                    double outSample[2];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const double cb = (m_bez[bezC + ch] * (1.0 - m_cycle)) + (m_bez[bezB + ch] * m_cycle);
                        const double ba = (m_bez[bezB + ch] * (1.0 - m_cycle)) + (m_bez[bezA + ch] * m_cycle);
                        const double cba = (m_bez[bezB + ch] + (cb * (1.0 - m_cycle)) + (ba * m_cycle)) * 0.125;
                        m_iirB[ch] = (m_iirB[ch] * keep) + (cba * lowpass);
                        outSample[ch] = m_iirB[ch];
                    }
                    xl[f] = float(outSample[0]);
                    xr[f] = float(outSample[1]);
                    m_fpd[0] ^= m_fpd[0] << 13; m_fpd[0] ^= m_fpd[0] >> 17; m_fpd[0] ^= m_fpd[0] << 5;
                    m_fpd[1] ^= m_fpd[1] << 13; m_fpd[1] ^= m_fpd[1] >> 17; m_fpd[1] ^= m_fpd[1] << 5;
                }
                // Flush what a decaying tail leaves behind.
                for(auto& v : m_iirA) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& v : m_iirB) if(std::fabs(v) < 1e-30) v = 0.0;
            }

            // One tick of the down-sampled rate: the three delay stages and the matrices.
            void step(const double regen)
            {
                double injected[2], out[3][2][4];
                for(int ch = 0; ch < 2; ++ch) injected[ch] = m_bez[bezSamp + ch] + m_bez[bezUnIn + ch];
                for(int k = 0; k < 4; ++k)
                    for(int ch = 0; ch < 2; ++ch) m_line[k].buf[ch][m_line[k].ring.w] = injected[ch] + (m_feedback[1 - ch][k] * regen);
                for(int ch = 0; ch < 2; ++ch) m_bez[bezUnIn + ch] = m_bez[bezSamp + ch];

                for(int stage = 0; stage < 3; ++stage)
                {
                    Line* lines = &m_line[stage * 4];
                    for(int k = 0; k < 4; ++k)
                    {
                        lines[k].ring.advance();
                        if(lines[k].ring.fast)
                        {
                            const int at = lines[k].ring.slot();
                            out[stage][0][k] = lines[k].buf[0][at]; out[stage][1][k] = lines[k].buf[1][at];
                        }
                        else for(int ch = 0; ch < 2; ++ch) out[stage][ch][k] = lines[k].ring.read(lines[k].buf[ch]);
                    }
                    if(stage == 2) break;
                    Line* next = &m_line[(stage + 1) * 4];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const double* o = out[stage][ch];
                        next[0].buf[ch][next[0].ring.w] = (o[0] - (o[1] + o[2] + o[3]));
                        next[1].buf[ch][next[1].ring.w] = (o[1] - (o[0] + o[2] + o[3]));
                        next[2].buf[ch][next[2].ring.w] = (o[2] - (o[0] + o[1] + o[3]));
                        next[3].buf[ch][next[3].ring.w] = (o[3] - (o[0] + o[1] + o[2]));
                    }
                }
                double result[2];
                for(int ch = 0; ch < 2; ++ch)
                {
                    const double* o = out[2][ch];
                    m_feedback[ch][0] = (o[0] - (o[1] + o[2] + o[3]));
                    m_feedback[ch][1] = (o[1] - (o[0] + o[2] + o[3]));
                    m_feedback[ch][2] = (o[2] - (o[0] + o[1] + o[3]));
                    m_feedback[ch][3] = (o[3] - (o[0] + o[1] + o[2]));
                    result[ch] = (o[0] + o[1] + o[2] + o[3]) / 8.0;
                    m_bez[bezC + ch] = m_bez[bezB + ch];
                    m_bez[bezB + ch] = m_bez[bezA + ch];
                    m_bez[bezA + ch] = result[ch];
                    m_bez[bezSamp + ch] = 0.0;
                }
                // The matrix outputs are the sums of the last stage; a decaying tail can leave denormals in the delay memory, so the feedback is flushed.
                for(auto& ch : m_feedback) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
            }

            // bez layout: each pair is (left, right).
            enum : int { bezA = 0, bezB = 2, bezC = 4, bezIn = 6, bezUnIn = 8, bezSamp = 10, bezTotal = 12 };

            double m_rate = 44100.0;
            std::array<float, 5> m_values{spaceParams[0].def, spaceParams[1].def, spaceParams[2].def, spaceParams[3].def, spaceParams[4].def};
            std::vector<double> m_mem;
            std::array<Line, 12> m_line{};
            double* m_pre[2] = {nullptr, nullptr};
            int m_countM = 1;
            double m_vib = 3.0, m_oldfpd = 429496.7295;
            double m_rotS = 0.0, m_rotC = 1.0, m_rotSd = 0.0, m_rotCd = 1.0;
            double m_iirA[2] = {0, 0}, m_iirB[2] = {0, 0};
            double m_feedback[2][4] = {};
            double m_bez[bezTotal] = {};
            double m_cycle = 1.0;
            uint32_t m_fpd[2] = {0x1badc0deu, 0x2f6e2b11u};
            double m_regen = 0.09375, m_attenuate = 0.0, m_lowpass = 0.25, m_drift = 0.0, m_derez = 1.0;
            uint32_t m_window = 0, m_quiet = 0;
            bool m_asleep = true;
        };
    }
}
