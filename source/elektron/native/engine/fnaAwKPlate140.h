#pragma once
// Our port of the Airwindows kPlate140 reverb as the Plate return kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M27). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Same signal path as upstream's double path: input pad, a bezier down-sampler ("DeRez"), a predelay, the SubTight low-cut split with its
// own VLF predelay, five stages of five delay lines joined by 5x5 matrices (3 x - 2 x the others; the fifth stage holds one allpass slot
// whose tap drifts for a little motion), the last matrix fed back into the first stage crossed between the channels through a soft
// "springback" nonlinearity and a blur, the bezier reconstruction and a +-1 clamp.
// Port changes: Dry/Wet is fixed at fully wet (the return has its own fader and the slot Mix); the dither and the tiny-noise denormal lines are
// gone (the xorshift step stays, so the vibrato wander draws the same sequence as upstream from the same seed); the generator starts from fixed
// seeds (upstream draws them from rand()) and a reset restores them, so native and WASM render the same; every sin is our own polynomial (no
// libm per sample) and the allpass vibrato's sine and cosine are advanced by a rotation per tick, re-synced from the polynomial at each call;
// the delay lines are one allocation made in prepare() (their lengths are constants); the return goes to sleep (state cleared, process() a
// cheap silence) after its input and output have been quiet for a whole trip round the loop, the predelays and the VLF delay.
// Loop gain: each of the five matrices is 5 x an orthogonal one and Regen tops out at 0.000295, so the linear gain of one trip is below
// 5^5 x 0.000295 = 0.92 at Regen 100 % (0.61 at 0 %): the tail always ends and no cap is needed.
// Knobs, plain names (upstream names in brackets): Input [Input, 100 % = unity], Regen [Regen], Predelay [Predlay], Lo-fi [DeRez: C = 1 - 0.9 * Lo-fi].
// The ids put Lo-fi at 3 like Space, so the host's name lookup (decay, brightness, detune, lofi, size / input, regen, predelay, lofi) never clashes.
#include "fnaAwToTape9.h"
#include "fnaAwGlideRing.h"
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
        inline constexpr uint16_t kindPlate = 24;

        enum PlateParam : uint16_t { plateInput = 0, plateRegen = 1, platePredelay = 2, plateLofi = 3 };

        inline constexpr std::array<ParamSpec, 4> plateParams{{
            {plateInput,    "input",    0, 100, 100, 6.0f, ParamSpec::Lin},
            {plateRegen,    "regen",    0, 100, 50,  6.0f, ParamSpec::Lin},
            {platePredelay, "predelay", 0, 100, 0,   6.0f, ParamSpec::Lin},
            {plateLofi,     "lofi",     0, 100, 0,   6.0f, ParamSpec::Lin},
        }};

        class PlateReturn final : public MixProcessor
        {
        public:
            static constexpr int stages = 5, width = 5, preMax = 16000;
            // Delay of each line (its last index; a line holds delay + 1 samples) in upstream order, [channel][stage][line].
            // Left A..Y in order; right E J O T Y / D I N S X / C H M R W / B G L Q V / A F K P U (the allpass is line 0 on the left, line 4 on the right).
            static constexpr int delays[2][stages][width] = {
                {{466, 233, 747, 70, 776}, {719, 130, 511, 148, 84}, {787, 124, 72, 667, 773}, {29, 710, 309, 773, 487}, {11, 73, 756, 627, 328}},
                {{776, 84, 773, 487, 328}, {70, 148, 667, 773, 627}, {747, 511, 72, 309, 756}, {233, 130, 124, 710, 73}, {466, 719, 787, 29, 11}}};
            static constexpr int allpassLine[2] = {0, 4};

            // Memory of one instance in bytes (all of it allocated in prepare()).
            static size_t memoryBytes() { return doubleCount() * sizeof(double); }

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_mem.assign(doubleCount(), 0.0);
                size_t at = 0;
                for(int ch = 0; ch < 2; ++ch)
                {
                    for(int s = 0; s < stages; ++s)
                        for(int k = 0; k < width; ++k) { m_line[ch][s][k].buf = m_mem.data() + at; m_line[ch][s][k].last = delays[ch][s][k]; at += size_t(delays[ch][s][k]) + 1; }
                    m_pre[ch] = m_mem.data() + at; at += preMax + 2;
                    m_vlf[ch] = m_mem.data() + at; at += preMax + 2;
                }
                design();
                reset();
                return true;
            }

            void reset() override
            {
                std::fill(m_mem.begin(), m_mem.end(), 0.0);
                for(auto& ch : m_line) for(auto& st : ch) for(auto& l : st) l.count = 1;
                m_preRing.clear(); m_vlfRing.clear();
                for(auto& ch : m_feedback) for(auto& v : ch) v = 0.0;
                for(auto& ch : m_feedblur) for(auto& v : ch) v = 0.0;
                for(auto& ch : m_spring) for(auto& v : ch) v = 0.0;
                for(auto& ch : m_sub) for(auto& v : ch) v = 0.0;
                for(auto& v : m_bez) v = 0.0;
                m_cycle = 1.0;
                m_phase[0] = 0.0; m_phase[1] = 0.78539816339744830962;
                m_vibA[0] = m_vibA[1] = m_vibB[0] = m_vibB[1] = 0.0;
                m_fpd[0] = 0x1badc0deu; m_fpd[1] = 0x2f6e2b11u;
                m_quiet = 0;
                m_asleep = true;
                rotation();
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= plateParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, plateParams[id].min, plateParams[id].max);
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
                if(m_quiet >= m_window) reset();   // a whole trip below -140 dB: asleep, memory cleared
            }

            [[nodiscard]] bool tailActive() const override { return !m_asleep; }

        private:
            struct Line { double* buf = nullptr; int count = 1; int last = 0; };

            static size_t doubleCount()
            {
                size_t total = 0;
                for(int ch = 0; ch < 2; ++ch)
                    for(int s = 0; s < stages; ++s)
                        for(int k = 0; k < width; ++k) total += size_t(delays[ch][s][k]) + 1;
                return total + 4 * size_t(preMax + 2);   // the lines of both channels, then the predelay and the VLF line of each channel
            }

            // sin for any |x| below a few thousand: reduce to +-3 pi, then the Taylor fold of Tape9.
            static double sine(double x)
            {
                constexpr double twoPi = 6.283185307179586;
                if(x > 9.42477796076938 || x < -9.42477796076938) x -= twoPi * std::floor(x * 0.15915494309189535 + 0.5);
                return toTapeSin(x);
            }

            // sin for |x| <= 1.2 without any fold (Taylor to x^13, error below 1e-11); the springback state keeps its argument within +-1.
            static double smallSine(const double x)
            {
                if(std::fabs(x) > 1.2) return sine(x);
                const double x2 = x * x;
                return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 + x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0 + x2 * (1.0 / 6227020800.0)))))));
            }

            // x - sin x without the cancellation of the small-x case.
            static double xMinusSine(const double x)
            {
                if(std::fabs(x) < 0.5)
                {
                    const double x2 = x * x;
                    return x * x2 * (1.0 / 6.0 + x2 * (-1.0 / 120.0 + x2 * (1.0 / 5040.0 + x2 * (-1.0 / 362880.0 + x2 * (1.0 / 39916800.0)))));
                }
                return x - sine(x);
            }

            // The allpass vibrato's sine and cosine start from the phase again at every call.
            void rotation()
            {
                for(int ch = 0; ch < 2; ++ch) { m_rotS[ch] = toTapeSin(m_phase[ch]); m_rotC[ch] = toTapeSin(m_phase[ch] + 1.5707963267948966); }
            }

            void design()
            {
                const double scale = m_rate / 44100.0;
                const double a = double(m_values[plateInput]) * 0.01, b = double(m_values[plateRegen]) * 0.01;
                const double c = 1.0 - 0.9 * double(m_values[plateLofi]) * 0.01, d = double(m_values[platePredelay]) * 0.01;
                m_inputPad = a;
                m_springScale = std::pow(1.0 - b, 3) * -0.0000001;
                m_springRebound = (b * b * 24.448) + 39.552;
                m_blur = (1.0 - b) * 0.5;
                const double regen = 1.0 - (1.0 - b) * (1.0 - b);
                m_regen = (regen * 0.0001) + 0.000195;
                double derez = c / scale;
                if(derez < 0.0005) derez = 0.0005;
                if(derez > 1.0) derez = 1.0;
                m_derez = 1.0 / double(int(1.0 / derez));
                m_preRing.cap = m_vlfRing.cap = preMax + 2;
                m_preRing.setTarget(int(double(preMax) * d * m_derez));
                m_vlfRing.setTarget(int(double(preMax) * m_derez));
                if(m_asleep) { m_preRing.snap(); m_vlfRing.snap(); }   // nothing to hear yet: no glide
                // One trip round the loop: the longest line of each stage, the predelay and the VLF delay (ticks of the down-sampled rate), plus a margin.
                int trip = 0;
                for(int s = 0; s < stages; ++s) { int longest = 0; for(int ch = 0; ch < 2; ++ch) for(int k = 0; k < width; ++k) longest = std::max(longest, delays[ch][s][k]); trip += longest; }
                m_window = uint32_t(std::min((double(trip + m_preRing.target + m_vlfRing.target) + 600.0) / m_derez, 4.0e6));
            }

            // The 5x5 matrix 3 x - 2 (sum of the others) of the five values o in place of out.
            static void matrix(const double* o, double* out)
            {
                const double total = o[0] + o[1] + o[2] + o[3] + o[4];
                for(int k = 0; k < width; ++k) out[k] = o[k] * 5.0 - total * 2.0;
            }

            void run(float* xl, float* xr, const uint32_t count)
            {
                const double derez = m_derez, pad = m_inputPad;
                for(uint32_t f = 0; f < count; ++f)
                {
                    double in[2] = {double(xl[f]), double(xr[f])};
                    if(pad < 1.0) { in[0] *= pad; in[1] *= pad; }

                    m_cycle += derez;
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        m_bez[bezSamp + ch] += (in[ch] + m_bez[bezIn + ch]) * derez;
                        m_bez[bezIn + ch] = in[ch];
                    }
                    if(m_cycle > 1.0)
                    {
                        m_cycle = 0.0;
                        tick();
                    }
                    double out[2];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const double cb = (m_bez[bezC + ch] * (1.0 - m_cycle)) + (m_bez[bezB + ch] * m_cycle);
                        const double ba = (m_bez[bezB + ch] * (1.0 - m_cycle)) + (m_bez[bezA + ch] * m_cycle);
                        const double cba = (m_bez[bezB + ch] + (cb * (1.0 - m_cycle)) + (ba * m_cycle)) * 0.125;
                        out[ch] = std::clamp(cba, -1.0, 1.0);
                    }
                    xl[f] = float(out[0]);
                    xr[f] = float(out[1]);
                    m_fpd[0] ^= m_fpd[0] << 13; m_fpd[0] ^= m_fpd[0] >> 17; m_fpd[0] ^= m_fpd[0] << 5;
                    m_fpd[1] ^= m_fpd[1] << 13; m_fpd[1] ^= m_fpd[1] >> 17; m_fpd[1] ^= m_fpd[1] << 5;
                }
                // Flush what a decaying tail leaves behind.
                for(auto& ch : m_sub) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& ch : m_spring) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& ch : m_feedblur) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& v : m_bez) if(std::fabs(v) < 1e-30) v = 0.0;
            }

            // One tick of the down-sampled rate: predelay, SubTight, the five delay stages and the matrices.
            void tick()
            {
                const double regen = m_regen;
                double avg[2];
                // predelay (both channels share the index)
                for(int ch = 0; ch < 2; ++ch) m_pre[ch][m_preRing.w] = m_bez[bezSamp + ch];
                m_preRing.advance();
                const double heard[2] = {m_preRing.read(m_pre[0]), m_preRing.read(m_pre[1])};
                for(int ch = 0; ch < 2; ++ch)
                {
                    avg[ch] = (heard[ch] + m_bez[bezUnIn + ch]) * 0.125;
                    m_bez[bezUnIn + ch] = heard[ch];
                }

                // SubTight: a low-cut that splits the lowest octaves off to the VLF predelay.
                double sub[2];
                for(int ch = 0; ch < 2; ++ch)
                {
                    double o = avg[ch] * 0.00187;
                    for(int i = 0; i < 3; ++i)
                    {
                        const double scale = 0.5 + std::fabs(o * 0.5);
                        o = m_sub[ch][i] + sine(m_sub[ch][i] - o) * scale;
                        m_sub[ch][i] = o * scale;
                    }
                    o = -o;
                    if(o > 0.25) o = 0.25;
                    if(o < -0.25) o = -0.25;
                    sub[ch] = o * 16.0;
                    avg[ch] -= sub[ch];
                }
                for(int ch = 0; ch < 2; ++ch) m_vlf[ch][m_vlfRing.w] = sub[ch];
                m_vlfRing.advance();
                for(int ch = 0; ch < 2; ++ch) avg[ch] += m_vlfRing.read(m_vlf[ch]) * 2.0;

                // Stage 1 takes the input and the crossed feedback.
                double o[2][width];
                for(int ch = 0; ch < 2; ++ch)
                    for(int k = 0; k < width; ++k) m_line[ch][0][k].buf[m_line[ch][0][k].count] = avg[ch] + (m_feedback[ch][k] * regen);
                double next[2][width];
                for(int s = 0; s < stages; ++s)
                {
                    if(s > 0)
                        for(int ch = 0; ch < 2; ++ch)
                        {
                            matrix(o[ch], next[ch]);
                            const int a = s == stages - 1 ? allpassLine[ch] : -1;
                            for(int k = 0; k < width; ++k)
                            {
                                Line& line = m_line[ch][s][k];
                                if(k == a)
                                {
                                    int ahead = line.count + 1; if(ahead > line.last) ahead -= line.last + 1;
                                    line.buf[line.count] = next[ch][k] - (line.buf[ahead] * 0.618033988749894848204586);
                                }
                                else line.buf[line.count] = next[ch][k];
                            }
                        }
                    for(int ch = 0; ch < 2; ++ch)
                        for(int k = 0; k < width; ++k)
                        {
                            Line& line = m_line[ch][s][k];
                            if(s == stages - 1 && k == allpassLine[ch])
                            {
                                // a delay slot becomes an allpass: what was stored goes out scaled, the slot's own oldest sample is added
                                const double stored = line.buf[line.count];
                                ++line.count; if(line.count > line.last) line.count = 0;
                                o[ch][k] = stored * 0.618033988749894848204586 + line.buf[line.count];
                            }
                            else
                            {
                                ++line.count; if(line.count > line.last) line.count = 0;
                                o[ch][k] = line.buf[line.count];
                            }
                        }
                }
                // Pitch drift of the allpass slot: a blend of the slot's output and its two previous ones.
                for(int ch = 0; ch < 2; ++ch)
                {
                    const int a = allpassLine[ch];
                    m_vibB[ch] = m_vibA[ch]; m_vibA[ch] = o[ch][a];
                    const double d = double(m_fpd[ch]) * 0.5e-13;
                    m_phase[ch] += d; if(m_phase[ch] > 6.283185307179586) m_phase[ch] -= 6.283185307179586;
                    const double sd = d - d * d * d * (1.0 / 6.0), cd = 1.0 - d * d * 0.5;
                    const double s = m_rotS[ch] * cd + m_rotC[ch] * sd, c = m_rotC[ch] * cd - m_rotS[ch] * sd;
                    m_rotS[ch] = s; m_rotC[ch] = c;
                    const double quad = s + 1.0;
                    if(quad < 1.0) o[ch][a] = (o[ch][a] * (1.0 - quad)) + (m_vibA[ch] * quad);
                    else o[ch][a] = (m_vibA[ch] * (1.0 - (quad - 1.0))) + (m_vibB[ch] * (quad - 1.0));
                }

                // The last matrix is the feedback, crossed: the left stage feeds the right input and the other way round.
                matrix(o[0], m_feedback[1]);
                matrix(o[1], m_feedback[0]);
                double result[2];
                for(int ch = 0; ch < 2; ++ch) result[ch] = (o[ch][0] + o[ch][1] + o[ch][2] + o[ch][3] + o[ch][4]) * 0.0016;

                const double rebound = m_springRebound, scale = m_springScale, blur = m_blur;
                for(int ch = 0; ch < 2; ++ch)
                    for(int k = 0; k < width; ++k)
                    {
                        double fb = m_feedback[ch][k], &spring = m_spring[ch][k];
                        if(std::fabs(fb) < 2000.0)
                        {
                            fb += (2.0 * fb * fb) * spring;
                            spring += xMinusSine(fb) * scale;
                        }
                        spring = smallSine(spring * 0.015625) * rebound;
                        const double blurred = (fb * (1.0 - blur)) + (m_feedblur[ch][k] * blur);
                        m_feedblur[ch][k] = fb;
                        m_feedback[ch][k] = std::fabs(blurred) < 1e-30 ? 0.0 : blurred;
                    }

                for(int ch = 0; ch < 2; ++ch)
                {
                    m_bez[bezC + ch] = m_bez[bezB + ch];
                    m_bez[bezB + ch] = m_bez[bezA + ch];
                    m_bez[bezA + ch] = result[ch];
                    m_bez[bezSamp + ch] = 0.0;
                }
            }

            // bez layout: each pair is (left, right).
            enum : int { bezA = 0, bezB = 2, bezC = 4, bezIn = 6, bezUnIn = 8, bezSamp = 10, bezTotal = 12 };

            double m_rate = 44100.0;
            std::array<float, 4> m_values{plateParams[0].def, plateParams[1].def, plateParams[2].def, plateParams[3].def};
            std::vector<double> m_mem;
            Line m_line[2][stages][width];
            double* m_pre[2] = {nullptr, nullptr};
            double* m_vlf[2] = {nullptr, nullptr};
            GlideRing m_preRing, m_vlfRing;
            double m_feedback[2][width] = {}, m_feedblur[2][width] = {}, m_spring[2][width] = {}, m_sub[2][3] = {};
            double m_bez[bezTotal] = {};
            double m_cycle = 1.0;
            double m_phase[2] = {0.0, 0.78539816339744830962}, m_rotS[2] = {0.0, 0.0}, m_rotC[2] = {1.0, 1.0}, m_vibA[2] = {0, 0}, m_vibB[2] = {0, 0};
            uint32_t m_fpd[2] = {0x1badc0deu, 0x2f6e2b11u};
            double m_inputPad = 1.0, m_springScale = 0.0, m_springRebound = 0.0, m_blur = 0.0, m_regen = 0.0, m_derez = 1.0;
                        uint32_t m_window = 0, m_quiet = 0;
            bool m_asleep = true;
        };
    }
}
