#pragma once
// Our port of the Airwindows Verbity2 reverb as the Hall return kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md section 13, RV3). The upstream *Proc.cpp is vendored for the port test only (engine/third_party/airwindows/);
// this file is written for the engine.
// Why this one: a dense, smooth hall. Five stages of five delay lines per channel (50 lines, prime lengths from 281 to 5003 samples at Size 100 %),
// each stage joined to the next by a 5x5 Householder matrix (5 I - 2 J, a gain of exactly 5), the last stage fed back crossed between the
// channels; the feedback is softened by a random one-pole whose coefficient wanders with a noise word (it makes the tail smooth and un-metallic
// instead of ringing); a high pass in front and a low pass behind, both steered by one Tone knob. No modulated delay, so it never wobbles.
// Port changes: Dry/Wet is fixed at fully wet (the return has its own fader and the insert its Mix); the dither and the tiny-noise denormal lines
// are gone (the xorshift step stays, so the softening draws the same sequence as upstream from the same seed); the generator starts from fixed
// seeds and a reset restores them, so native and WASM render the same; the 50 lines are one allocation made in prepare() (they do not depend on
// the rate); a Size change glides the line lengths (GlideRing, a short pitch bend) instead of jumping the wrap point; Decay is capped so the
// loop gain stays at or below 0.96 (upstream's Long at 100 % is a loop gain of 1.0: it never ends); the return goes to sleep (state cleared,
// process() a cheap silence) after its input and output have been quiet for a whole trip round the loop.
// Added: Width, our own knob. Upstream gives both channels the same 25 line lengths, so a mono source (a drum track) comes out as a nearly mono
// tail. Width makes the right channel's lines up to 7 % longer (0 % = upstream's lengths exactly, which the port test uses); the two sides then ring
// at different times and the tail spreads. The matrices and the cross feedback are untouched.
// Output level: upstream's wet sits 6 dB above the other returns on pink noise at -18 dBFS RMS (fnaMixGainTest), so the port's output is x outputGain = 0.5 (a power of
// two, exact in float), which puts Hall within a dB of Space and Plate. The port test compares with upstream times the same constant.
// Knobs, plain names (upstream names in brackets): Decay [Long, capped], Size [Big], Tone [Mulch], Width [none].
#include "fnaAwGlideRing.h"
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
        inline constexpr uint16_t kindHall = 64;

        enum HallParam : uint16_t { hallDecay = 0, hallSize = 1, hallTone = 2, hallWidth = 3 };

        inline constexpr std::array<ParamSpec, 4> hallParams{{
            {hallDecay, "decay", 0, 100, 40, 6.0f, ParamSpec::Lin},
            {hallSize,  "hallsize",  0, 100, 70, 6.0f, ParamSpec::Lin},
            {hallTone,  "halltone",  0, 100, 35, 6.0f, ParamSpec::Lin},
            {hallWidth, "hallwidth", 0, 100, 60, 6.0f, ParamSpec::Lin},
        }};

        class HallReturn final : public MixProcessor
        {
        public:
            // Upstream order: stage 1 A B C D E, stage 2 F G H I J, stage 3 K L M N O, stage 4 P Q R S T, stage 5 U V W X Y (base length at Size 1.0).
            static constexpr std::array<int, 25> baseLength{{5003, 4349, 3323, 2141, 677, 4951, 4157, 2791, 1811, 643, 4919, 3929, 2767, 1733, 439,
                                                             4799, 3529, 2389, 1171, 349, 4751, 3329, 2347, 787, 281}};
            static constexpr double regenCap = 0.96;
            static constexpr double outputGain = 0.5;   // -6.02 dB: the level of the other returns
            static constexpr double widthMax = 0.07;   // the right lines are up to 7 % longer at Width 100 %   // the loop gain at Decay 100 %; upstream's Long 1.0 is 1.0

            static size_t memoryBytes()
            {
                size_t doubles = 0;
                for(const int base : baseLength) doubles += 2 * (size_t(base) + 3) + capacityRight(base);
                return doubles * sizeof(double);
            }

            // The upstream Long knob that gives the same regeneration as this port's Decay percent (the port test drives upstream with it).
            static double upstreamLong(const double decayPercent)
            {
                const double d = std::clamp(decayPercent, 0.0, 100.0) * 0.01;
                return 1.0 - std::cbrt(1.0 - regenCap * (1.0 - (1.0 - d) * (1.0 - d) * (1.0 - d)));
            }

            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                size_t total = 0;
                for(const int base : baseLength) total += 2 * (size_t(base) + 3) + capacityRight(base);
                m_mem.assign(total, 0.0);
                size_t at = 0;
                for(size_t i = 0; i < 25; ++i)
                {
                    const size_t capL = size_t(baseLength[i]) + 3, capR = size_t(baseLength[i]) + 3 + capacityRight(baseLength[i]);
                    m_line[i].buf[0] = m_mem.data() + at; m_line[i].ring[0].cap = int(capL); at += capL;
                    m_line[i].buf[1] = m_mem.data() + at; m_line[i].ring[1].cap = int(capR); at += capR;
                }
                design();
                reset();
                return true;
            }

            void reset() override
            {
                std::fill(m_mem.begin(), m_mem.end(), 0.0);
                for(auto& line : m_line) { line.ring[0].clear(); line.ring[1].clear(); }
                for(auto& v : m_iirA) v = 0.0;
                for(auto& v : m_iirB) v = 0.0;
                for(auto& ch : m_fb) for(auto& v : ch) v = 0.0;
                for(auto& ch : m_prev) for(auto& v : ch) v = 0.0;
                for(auto& ch : m_ref) for(auto& v : ch) v = 0.0;
                m_cycle = 0;
                m_fpd[0] = 0x1badc0deu; m_fpd[1] = 0x2f6e2b11u;
                m_quiet = 0;
                m_asleep = true;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= hallParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, hallParams[id].min, hallParams[id].max);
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
                run(l, r, n);
                float outPeak = 0.0f;
                for(uint32_t i = 0; i < n; ++i) outPeak = std::max(outPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                if(!(outPeak <= 1e30f)) { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); return; }
                if(outPeak > 1e-7f) m_quiet = 0; else if(!loud) m_quiet += n;
                if(m_quiet >= m_window) reset();   // a whole trip round the loop below -140 dB: asleep, memory cleared
            }

            [[nodiscard]] bool tailActive() const override { return !m_asleep; }

        private:
            struct Line { double* buf[2] = {nullptr, nullptr}; GlideRing ring[2]; };

            static size_t capacityRight(const int base) { return size_t(double(base) * widthMax) + 1; }

            void design()
            {
                const double scale = m_rate / 44100.0;
                const double a = double(m_values[hallSize]) * 0.01, b = double(m_values[hallDecay]) * 0.01, c = double(m_values[hallTone]) * 0.01, w = double(m_values[hallWidth]) * 0.01 * widthMax;
                m_cycleEnd = std::clamp(int(std::floor(scale)), 1, 4);
                const double size = (a * a * 0.9) + 0.1;
                const double tail = 1.0 - b;
                m_regen = (1.0 - tail * tail * tail) * regenCap * 0.00032;
                m_lowpass = (1.0 - c * 0.75) / std::sqrt(scale);
                m_highpass = (0.007 + c * 0.022) / std::sqrt(scale);
                m_interpMax = 0.07 + c * 0.4;
                for(size_t i = 0; i < 25; ++i)
                {
                    m_line[i].ring[0].setTarget(int(double(baseLength[i]) * size));
                    m_line[i].ring[1].setTarget(int(double(baseLength[i]) * size * (1.0 + w)));
                    if(m_asleep) { m_line[i].ring[0].snap(); m_line[i].ring[1].snap(); }
                }
                const double trip = double(m_line[0].ring[1].target + m_line[5].ring[1].target + m_line[10].ring[1].target + m_line[15].ring[1].target + m_line[20].ring[1].target + 25) * m_cycleEnd;
                m_window = uint32_t(std::min(trip + 600.0, 4.0e6));
            }

            void run(float* xl, float* xr, const uint32_t count)
            {
                const double regen = m_regen, lowpass = m_lowpass, highpass = m_highpass, interpMax = m_interpMax;
                const int cycleEnd = m_cycleEnd;
                if(m_cycle > cycleEnd - 1) m_cycle = cycleEnd - 1;
                for(uint32_t f = 0; f < count; ++f)
                {
                    double x[2] = {double(xl[f]), double(xr[f])};
                    double interp[2];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        m_iirA[ch] = (m_iirA[ch] * (1.0 - highpass)) + (x[ch] * highpass);
                        x[ch] -= m_iirA[ch];
                        interp[ch] = interpMax + (interpMax * (double(m_fpd[ch]) / 4294967295.0));
                    }
                    ++m_cycle;
                    if(m_cycle == cycleEnd)
                    {
                        tick(x, interp, regen);
                        references(x, cycleEnd);
                        m_cycle = 0;
                    }
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const double v = m_ref[ch][m_cycle];
                        m_iirB[ch] = (m_iirB[ch] * (1.0 - lowpass)) + (v * lowpass);
                    }
                    xl[f] = float(m_iirB[0] * outputGain);
                    xr[f] = float(m_iirB[1] * outputGain);
                    m_fpd[0] ^= m_fpd[0] << 13; m_fpd[0] ^= m_fpd[0] >> 17; m_fpd[0] ^= m_fpd[0] << 5;
                    m_fpd[1] ^= m_fpd[1] << 13; m_fpd[1] ^= m_fpd[1] >> 17; m_fpd[1] ^= m_fpd[1] << 5;
                }
                for(auto& v : m_iirA) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& v : m_iirB) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& ch : m_fb) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
                for(auto& ch : m_prev) for(auto& v : ch) if(std::fabs(v) < 1e-30) v = 0.0;
            }

            // The sample the down-sampled ticks hand back: upstream's lastRef line (linear interpolation between this tick and the last).
            void references(const double* x, const int cycleEnd)
            {
                for(int ch = 0; ch < 2; ++ch)
                {
                    double* ref = m_ref[ch];
                    const double v = x[ch];
                    if(cycleEnd == 4) { ref[0] = ref[4]; ref[2] = (ref[0] + v) / 2; ref[1] = (ref[0] + ref[2]) / 2; ref[3] = (ref[2] + v) / 2; ref[4] = v; }
                    else if(cycleEnd == 3) { ref[0] = ref[3]; ref[2] = (ref[0] + ref[0] + v) / 3; ref[1] = (ref[0] + v + v) / 3; ref[3] = v; }
                    else if(cycleEnd == 2) { ref[0] = ref[2]; ref[1] = (ref[0] + v) / 2; ref[2] = v; }
                    else ref[0] = v;
                }
            }

            // One reverb tick: soften the feedback, write the five first lines, run the five stages, form the feedback and the output (left in x).
            void tick(double* x, const double* interp, const double regen)
            {
                for(int ch = 0; ch < 2; ++ch)
                    for(int k = 0; k < 5; ++k)
                    {
                        double& fb = m_fb[ch][k];
                        fb = (fb * (1.0 - interp[ch])) + (m_prev[ch][k] * interp[ch]);
                        m_prev[ch][k] = fb;
                        m_line[k].buf[ch][m_line[k].ring[ch].w] = x[ch] + (fb * (regen * (1.0 - std::fabs(fb * regen))));
                    }
                double out[2][5];
                for(int stage = 0; stage < 5; ++stage)
                {
                    Line* lines = &m_line[stage * 5];
                    for(int k = 0; k < 5; ++k)
                    {
                        for(int ch = 0; ch < 2; ++ch)
                        {
                            lines[k].ring[ch].advance();
                            out[ch][k] = lines[k].ring[ch].fast ? lines[k].buf[ch][lines[k].ring[ch].slot()] : lines[k].ring[ch].read(lines[k].buf[ch]);
                        }
                    }
                    if(stage == 4) break;
                    Line* next = &m_line[(stage + 1) * 5];
                    for(int ch = 0; ch < 2; ++ch)
                    {
                        const double sum = out[ch][0] + out[ch][1] + out[ch][2] + out[ch][3] + out[ch][4];
                        for(int k = 0; k < 5; ++k) next[k].buf[ch][next[k].ring[ch].w] = 5.0 * out[ch][k] - 2.0 * sum;
                    }
                }
                // The last matrix feeds back crossed between the channels: from the left side index 0, 2, 4 go to the right and 1, 3 stay; from the right side the other way.
                double result[2];
                for(int ch = 0; ch < 2; ++ch)
                {
                    const double sum = out[ch][0] + out[ch][1] + out[ch][2] + out[ch][3] + out[ch][4];
                    for(int k = 0; k < 5; ++k)
                    {
                        const int dest = (k % 2 == 0) ? 1 - ch : ch;
                        m_fb[dest][k] = 5.0 * out[ch][k] - 2.0 * sum;
                    }
                    result[ch] = sum * 0.0016;
                }
                x[0] = result[0]; x[1] = result[1];
            }

            double m_rate = 44100.0;
            std::array<float, 4> m_values{hallParams[0].def, hallParams[1].def, hallParams[2].def, hallParams[3].def};
            std::vector<double> m_mem;
            std::array<Line, 25> m_line{};
            double m_iirA[2] = {0, 0}, m_iirB[2] = {0, 0};
            double m_fb[2][5] = {}, m_prev[2][5] = {}, m_ref[2][7] = {};
            int m_cycle = 0, m_cycleEnd = 1;
            uint32_t m_fpd[2] = {0x1badc0deu, 0x2f6e2b11u};
            double m_regen = 0.0, m_lowpass = 1.0, m_highpass = 0.01, m_interpMax = 0.1;
            uint32_t m_window = 0, m_quiet = 0;
            bool m_asleep = true;
        };
    }
}
