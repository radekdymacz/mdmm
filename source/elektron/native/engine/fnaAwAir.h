#pragma once
// Our port of the Airwindows Air2 as the Air insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md
// "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M42). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// What it does (read from the source): it adds an "air" band to the sound without a filter shelf. Three detectors run in parallel on the input, each
// a pair of leaky accumulators (even / odd) fed with the difference between the new and the previous sample and swapped every turn, so each reacts to
// the content near one high frequency: Top (upstream Hiss, about 22 kHz at 44.1 kHz, fed every turn), Sparkle (upstream Glitter, about 15 kHz, a
// three-phase ring fed every third turn) and Air (about 11 kHz, two alternating pairs). Each has a signed intensity (the knob, bent by a cubic: the
// negative half is scaled by 0.575 / 0.713 / 0.571), a Q (1.5 + |intensity| / 2) that sets how fast its memory leaks, and a gate (|intensity| < 0.0001
// = the detector sleeps). Their sum, the "correction", is the air band. Silk (D) bends it: x = correction * s - 1 goes through a sin() soft clip,
// the sin(1) offset is added back (so a correction of 0 is exactly 0), and the result is divided by s again, s = Silk^3 * 4 + 0.0001; a small s is
// linear, a big s rounds the air band's peaks. At sample rates of 88.2 kHz and up the detectors run on every 2nd, 3rd or 4th sample (floor(rate / 44100),
// held to 1..4) and the band is linearly interpolated between runs and averaged by up to three two-tap smoothers.
// The output is dry * min(1, (1 - Mix) * 4) + band * 4 * Mix. So Amount [Dry/Wet] is not a plain blend: at 25 % the dry is untouched and the band is
// added at unity; up to 75 % the dry stays at full level and the band grows to 3x; above that the dry fades out and only the band is left. Amount is
// kept as a knob (the dry level logic is part of the sound); the slot Mix then blends the whole result with the dry. Default 25 %.
// Knobs, plain names (upstream names in brackets), in slot order: Top [Hiss] -100..100 %, Sparkle [Glitter] -100..100 %, Air [Air] -100..100 %,
// Silk [Silk] 0..100 %, Amount [Dry/Wet] 0..100 %. Positive boosts, negative cuts. With the three at 0 % the band is silent and the slot is neutral
// while Amount is 75 % or less.
// Port changes: no dither and no tiny-noise line; a non-finite sample reads as 0 and a huge one is held at +-1000; the three intensities and Amount glide
// linearly over each block (the Q values follow); a detector that wakes up from its gate starts from a clean state (upstream keeps whatever it held when
// it was gated off); sin() is a polynomial (error under 1e-13). No latency. The memory leaks within a few hundred samples: tailActive() is true until
// all of it is below -140 dB.
#include "fnaAwMath.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertAir = 38;

        enum AirParam : uint16_t { airTop = 0, airSparkle = 1, airAir = 2, airSilk = 3, airAmount = 4 };

        inline constexpr std::array<ParamSpec, 5> airParams{{
            {airTop, "top", -100, 100, 0, 0.0f, ParamSpec::Lin},
            {airSparkle, "sparkle", -100, 100, 0, 0.0f, ParamSpec::Lin},
            {airAir, "air", -100, 100, 30, 0.0f, ParamSpec::Lin},
            {airSilk, "silk", 0, 100, 0, 0.0f, ParamSpec::Lin},
            {airAmount, "airlevel", 0, 100, 25, 0.0f, ParamSpec::Lin},
        }};

        class AirProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                const double scale = (rate > 0 ? rate : 44100.0) / 44100.0;
                m_cycleEnd = std::clamp(int(std::floor(scale)), 1, 4);
                design();
                reset();
                return true;
            }

            void reset() override
            {
                for(int k = 0; k < 3; ++k) m_i[k] = m_iTarget[k];
                m_mix = m_mixTarget;
                for(auto& c : m_ch) c = Chan{};
                m_cycle = 0; m_flipA = m_flipB = m_flop = false; m_count = 1;
                m_tail = false;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= airParams.size() || !std::isfinite(value)) return;
                const bool wasActive[3] = {active(m_iTarget[0]), active(m_iTarget[1]), active(m_iTarget[2])};
                m_values[id] = std::clamp(value, airParams[id].min, airParams[id].max);
                design();
                for(int k = 0; k < 3; ++k) if(!wasActive[k] && active(m_iTarget[k])) wake(k);
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                double dI[3];
                for(int k = 0; k < 3; ++k) dI[k] = (m_iTarget[k] - m_i[k]) * inv;
                const double dMix = (m_mixTarget - m_mix) * inv;
                const double intensity = m_silk;
                const int cycleEnd = m_cycleEnd;
                for(uint32_t s = 0; s < n; ++s)
                {
                    const double f = double(s + 1);
                    const double hiI = m_i[0] + dI[0] * f, tripI = m_i[1] + dI[1] * f, airI = m_i[2] + dI[2] * f, mix = m_mix + dMix * f;
                    double drymix = (1.0 - mix) * 4.0;
                    if(drymix > 1.0) drymix = 1.0;
                    double in[2] = {awmath::sanitise(l[s]), awmath::sanitise(r[s])};
                    const double dry[2] = {in[0], in[1]};
                    ++m_cycle;
                    if(m_cycle == cycleEnd)
                    {
                        double corr[2] = {0.0, 0.0};
                        if(std::fabs(hiI) > 0.0001)
                        {
                            const double hiQ = 1.5 + std::fabs(hiI * 0.5);
                            for(int c = 0; c < 2; ++c)
                            {
                                Band& b = m_ch[c].c;
                                double factor = b.prev - in[c];
                                if(m_flop) { b.even += factor; b.odd -= factor; factor = b.even * hiI; }
                                else { b.odd += factor; b.even -= factor; factor = b.odd * hiI; }
                                b.odd = (b.odd - ((b.odd - b.even) / 256.0)) / hiQ;
                                b.even = (b.even - ((b.even - b.odd) / 256.0)) / hiQ;
                                b.prev = in[c];
                                corr[c] += factor;
                            }
                            m_flop = !m_flop;
                        }
                        if(std::fabs(tripI) > 0.0001)
                        {
                            const double tripQ = 1.5 + std::fabs(tripI * 0.5);
                            if(m_count < 1 || m_count > 3) m_count = 1;
                            for(int c = 0; c < 2; ++c)
                            {
                                Chan& ch = m_ch[c];
                                double factor = ch.tripPrev - in[c];
                                switch(m_count)
                                {
                                    case 1: ch.tripA += factor; ch.tripC -= factor; factor = ch.tripA * tripI; break;
                                    case 2: ch.tripB += factor; ch.tripA -= factor; factor = ch.tripB * tripI; break;
                                    default: ch.tripC += factor; ch.tripB -= factor; factor = ch.tripC * tripI; break;
                                }
                                ch.tripPrev = ch.tripMid; ch.tripMid = in[c];
                                ch.tripA /= tripQ; ch.tripB /= tripQ; ch.tripC /= tripQ;
                                corr[c] += factor;
                            }
                            ++m_count;
                        }
                        if(std::fabs(airI) > 0.0001)
                        {
                            const double airQ = 1.5 + std::fabs(airI * 0.5);
                            const bool useA = m_flop;
                            const bool flip = useA ? m_flipA : m_flipB;
                            for(int c = 0; c < 2; ++c)
                            {
                                Band& b = useA ? m_ch[c].a : m_ch[c].b;
                                double factor = b.prev - in[c];
                                if(flip) { b.even += factor; b.odd -= factor; factor = b.even * airI; }
                                else { b.odd += factor; b.even -= factor; factor = b.odd * airI; }
                                b.odd = (b.odd - ((b.odd - b.even) / 256.0)) / airQ;
                                b.even = (b.even - ((b.even - b.odd) / 256.0)) / airQ;
                                b.prev = in[c];
                                corr[c] += factor;
                            }
                            if(useA) m_flipA = !m_flipA; else m_flipB = !m_flipB;
                        }
                        for(int c = 0; c < 2; ++c)
                        {
                            double x = corr[c] * intensity - 1.0;
                            double bridge = std::fabs(x);
                            if(bridge > 1.57079633) bridge = 1.57079633;
                            bridge = awmath::sinQuarter(bridge);
                            x = x > 0 ? bridge : -bridge;
                            x += m_postsine;
                            x /= intensity;
                            in[c] = x * 4.0 * mix;
                            double* ref = m_ch[c].lastRef.data();
                            if(cycleEnd == 4)
                            {
                                ref[0] = ref[4];
                                ref[2] = (ref[0] + in[c]) / 2; ref[1] = (ref[0] + ref[2]) / 2; ref[3] = (ref[2] + in[c]) / 2; ref[4] = in[c];
                            }
                            else if(cycleEnd == 3)
                            {
                                ref[0] = ref[3];
                                ref[2] = (ref[0] + ref[0] + in[c]) / 3; ref[1] = (ref[0] + in[c] + in[c]) / 3; ref[3] = in[c];
                            }
                            else if(cycleEnd == 2)
                            {
                                ref[0] = ref[2];
                                ref[1] = (ref[0] + in[c]) / 2; ref[2] = in[c];
                            }
                            else ref[0] = in[c];
                        }
                        m_cycle = 0;
                    }
                    for(int c = 0; c < 2; ++c)
                    {
                        double* ref = m_ch[c].lastRef.data();
                        double x = ref[m_cycle];
                        // multi-pole average using the lastRef slots 5..7 (upstream's fall-through switch)
                        if(cycleEnd >= 4) { ref[8] = x; x = (x + ref[7]) * 0.5; ref[7] = ref[8]; }
                        if(cycleEnd >= 3) { ref[8] = x; x = (x + ref[6]) * 0.5; ref[6] = ref[8]; }
                        if(cycleEnd >= 2) { ref[8] = x; x = (x + ref[5]) * 0.5; ref[5] = ref[8]; }
                        x += dry[c] * (drymix < 1.0 ? drymix : 1.0);
                        in[c] = x;
                    }
                    l[s] = float(in[0]); r[s] = float(in[1]);
                }
                for(int k = 0; k < 3; ++k) m_i[k] = m_iTarget[k];
                m_mix = m_mixTarget;
                settle();
            }

            [[nodiscard]] bool tailActive() const override { return m_tail; }
            [[nodiscard]] bool neutral() const override
            {
                return !active(m_iTarget[0]) && !active(m_iTarget[1]) && !active(m_iTarget[2]) && !active(m_i[0]) && !active(m_i[1]) && !active(m_i[2])
                    && !m_tail && m_mix <= 0.75 && m_mixTarget <= 0.75;
            }

        private:
            struct Band { double prev = 0.0, even = 0.0, odd = 0.0; };
            struct Chan
            {
                Band a, b, c;   // Air (two rings), Top
                double tripPrev = 0.0, tripMid = 0.0, tripA = 0.0, tripB = 0.0, tripC = 0.0;
                std::array<double, 9> lastRef{};
            };

            static bool active(const double intensity) { return std::fabs(intensity) > 0.0001; }

            void wake(const int band)
            {
                for(Chan& ch : m_ch)
                {
                    if(band == 0) ch.c = Band{};
                    else if(band == 1) { ch.tripPrev = ch.tripMid = ch.tripA = ch.tripB = ch.tripC = 0.0; }
                    else { ch.a = Band{}; ch.b = Band{}; }
                }
            }

            // Zero everything once the live memory is below -140 dB (gated detectors hold nothing that matters).
            void settle()
            {
                double peak = 0.0;
                auto band = [&](const Band& b) { peak = std::max({peak, std::fabs(b.prev), std::fabs(b.even), std::fabs(b.odd)}); };
                for(const Chan& ch : m_ch)
                {
                    if(active(m_iTarget[0])) band(ch.c);
                    if(active(m_iTarget[1])) peak = std::max({peak, std::fabs(ch.tripPrev), std::fabs(ch.tripMid), std::fabs(ch.tripA), std::fabs(ch.tripB), std::fabs(ch.tripC)});
                    if(active(m_iTarget[2])) { band(ch.a); band(ch.b); }
                    for(const double v : ch.lastRef) peak = std::max(peak, std::fabs(v));
                }
                if(peak < 1e-7) { for(auto& ch : m_ch) ch = Chan{}; m_tail = false; }
                else m_tail = true;
            }

            static double bend(double knob, const double negScale)
            {
                if(knob < 0.0) knob *= negScale;
                return -(knob * knob * knob);
            }

            void design()
            {
                m_iTarget[0] = bend(double(m_values[airTop]) / 100.0, 0.57525);
                m_iTarget[1] = bend(double(m_values[airSparkle]) / 100.0, 0.71325);
                m_iTarget[2] = bend(double(m_values[airAir]) / 100.0, 0.5712);
                const double d = double(m_values[airSilk]) / 100.0;
                m_silk = d * d * d * 4.0 + 0.0001;
                m_mixTarget = double(m_values[airAmount]) / 100.0;
            }

            std::array<float, 5> m_values{airParams[0].def, airParams[1].def, airParams[2].def, airParams[3].def, airParams[4].def};
            int m_cycleEnd = 1, m_cycle = 0, m_count = 1;
            bool m_flipA = false, m_flipB = false, m_flop = false, m_tail = false;
            double m_i[3] = {0.0, 0.0, 0.0}, m_iTarget[3] = {0.0, 0.0, 0.0};
            double m_mix = 0.25, m_mixTarget = 0.25, m_silk = 0.0001;
            const double m_postsine = awmath::sinQuarter(1.0);
            std::array<Chan, 2> m_ch{};
        };
    }
}
