#pragma once
// Our port of the Airwindows ZLowpass2 as the Filter return kind and the Filter insert kind (Chris Johnson, MIT; upstream commit e68f75154ed0,
// docs/PROVENANCE.md "Airwindows code (MIT)"; docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M32). The upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine.
// Signal path as upstream (per channel): the input is scaled by Input (a gain of (10 x Input)^4, so 10 % is unity) and clipped at +-1, scaled by a
// trim that follows the cutoff, and runs through a chain of up to four identical 2-pole low-pass biquads (damping 0.7071, the cutoff set by
// Cutoff), each clipped at +-1 and entered through a divide by a clip factor that also follows the cutoff; Poles fades the chain in: 0 % is the
// input untouched, 50 % is one stage (2 poles), then each further quarter of the knob's square adds one stage, 100 % is four (8 poles). After the
// chain an "op-amp" stage: a very slow high-pass (the DC blocker), two fixed 15.5 kHz low-pass biquads with a soft 5th-power curve between them,
// and Output (a gain of 10 x Output, so 100 % is x10, which makes up for the trim). Cutoff 0..100 % = cube law from 78 Hz to 19 kHz at 48 kHz.
// Knobs, plain names (upstream names in brackets): Input [Input] 0..100 %, Cutoff [Freq] 0..100 %, Output [Output] 0..100 %, Poles [Poles]
// 0..100 %. Output defaults to 30 % (upstream 100 %): the passband gain follows the cutoff as upstream's does (one stage, 1 kHz, Output 100 %: +10 dB at
// Cutoff 50 %, +21 dB at 100 %, -38 dB at 0 % where the corner is above the tone), and 30 % makes the default setting close to unity. There is no Dry/Wet upstream: Poles 0 % is the dry sound, the slot Mix (insert) or the return fader blends.
// Smoothing: upstream moves the biquad coefficients, Input, Output and Poles linearly over each block (no zipper noise); its trim and clip factor
// step at the block edge. The port glides those two as well, so a cutoff sweep, even a jump of the whole knob, has no step in the sound (a held
// setting equals upstream exactly; only the block of a Cutoff move differs from upstream).
// Port changes: no dither and no tiny-noise denormal lines (silence stays silence); a non-finite sample reads as 0 and a huge one is held at
// +-1000 before the input gain; the cutoff is held under 0.49 of the sample rate; the filter state is flushed to zero once it is below -140 dB
// so the tail ends. No latency. The memory is the biquad state: tailActive() is true while it rings, never neutral.
// Input drive at 2x (2026-11-12, docs/PERFORMANCE.md "Aliasing audit"): with Input above its default the hard clip at +-1 after the Input gain is run at twice the rate
// (an order-9 IIR half-band pair, fnaMixOversample2x.h, around that one clip; the biquad stages stay at the host rate). At the default Input the stage is bypassed and the
// path is the old one, bit for bit, at no extra cost. The 2x path adds about one sample of all-pass delay; the switch is a 64-sample linear cross-fade between the plain clip
// and the 2x clip, per sample, so a knob move across the default, a block of any size and a reset have no step in the sound.
// One class serves both roles: the return (kind 30, key "filter") and the insert (kind 31, key "ins-filter") share the code and the four knobs.
#include "fnaMixOversample2x.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindFilter = 30, kindInsertFilter = 31;

        // The ids are chosen so each plain name means one id everywhere (the host name tables are flat): input 0 as in Plate and Tube, output 1 as in Drum
        // Punch, cutoff 2 (new; "freq" is 3 in the modulation kinds and 2 in Sub Boost), poles 3.
        enum FilterParam : uint16_t { filterInput = 0, filterOutput = 1, filterCutoff = 2, filterPoles = 3 };

        inline constexpr std::array<ParamSpec, 4> filterParams{{
            {filterInput, "input", 0, 100, 10, 0.0f, ParamSpec::Lin},
            {filterOutput, "output", 0, 100, 36, 0.0f, ParamSpec::Lin},
            {filterCutoff, "cutoff", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {filterPoles, "poles", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        class FilterProcessor final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                design();
                reset();
                return true;
            }

            void reset() override
            {
                m_coef = m_coefTarget;
                m_inTrim = m_inTrimTarget; m_outTrim = m_outTrimTarget; m_wet = m_wetTarget; m_trim = m_trimTarget; m_clip = m_clipTarget;
                for(auto& c : m_ch) c = Chan{};
                m_tail = false;
                m_osW = m_osTarget ? 1.0 : 0.0;
            }

            void setParam(const uint16_t id, const float value) override
            {
                if(id >= filterParams.size() || !std::isfinite(value)) return;
                m_values[id] = std::clamp(value, filterParams[id].min, filterParams[id].max);
                design();
            }

            void process(float* l, float* r, const uint32_t n) override
            {
                if(n == 0) return;
                const double inv = 1.0 / double(n);
                const Coef cA = m_coef, cB = m_coefTarget;
                const double inA = m_inTrim, inB = m_inTrimTarget, outA = m_outTrim, outB = m_outTrimTarget, wetA = m_wet, wetB = m_wetTarget;
                const double trimA = m_trim, trimB = m_trimTarget, clipA = m_clip, clipB = m_clipTarget;
                const bool glide = !(sameCoef(cA, cB) && inA == inB && outA == outB && wetA == wetB && trimA == trimB && clipA == clipB);
                const double iirAmount = m_iirAmount;
                Chan a = m_ch[0], b = m_ch[1];
                double osW = m_osW;
                const double osGoal = m_osTarget ? 1.0 : 0.0;
                if(osW == 0.0 && m_osTarget) { a.os.reset(); b.os.reset(); }   // a cold start under a fade that begins at 0
                for(uint32_t k = 0; k < n; ++k)
                {
                    osW += std::clamp(osGoal - osW, -osStep, osStep);
                    // upstream: sample k sits (k + 1) / n of the way from the end of the last block to this block's target
                    const double w = glide ? double(k + 1) * inv : 1.0;
                    Coef c = cB;
                    double inTrim = inB, outTrim = outB, wet = wetB, trim = trimB, clip = clipB;
                    if(glide)
                    {
                        c.a0 = cA.a0 + (cB.a0 - cA.a0) * w; c.a1 = cA.a1 + (cB.a1 - cA.a1) * w; c.a2 = cA.a2 + (cB.a2 - cA.a2) * w;
                        c.b1 = cA.b1 + (cB.b1 - cA.b1) * w; c.b2 = cA.b2 + (cB.b2 - cA.b2) * w;
                        inTrim = inA + (inB - inA) * w; outTrim = outA + (outB - outA) * w; wet = wetA + (wetB - wetA) * w;
                        trim = trimA + (trimB - trimA) * w; clip = clipA + (clipB - clipA) * w;
                    }
                    // four stages that bypass in turn: each weight goes 0..1 and stays at 1 beyond its quarter of the knob
                    double wA = 1.0, wB = 1.0, wC = 1.0, wD = wet * 4.0;
                    if(wD < 1.0) { wA = wD; wB = 0.0; wC = 0.0; wD = 0.0; }
                    else if(wD < 2.0) { wB = wD - 1.0; wC = 0.0; wD = 0.0; }
                    else if(wD < 3.0) { wC = wD - 2.0; wD = 0.0; }
                    else wD -= 3.0;
                    const double back = 1.0 / clip;
                    l[k] = float(channel(a, sane(l[k]), c, inTrim, outTrim, trim, back, wA, wB, wC, wD, iirAmount, osW));
                    r[k] = float(channel(b, sane(r[k]), c, inTrim, outTrim, trim, back, wA, wB, wC, wD, iirAmount, osW));
                }
                m_ch[0] = a; m_ch[1] = b; m_osW = osW;
                m_coef = cB; m_inTrim = inB; m_outTrim = outB; m_wet = wetB; m_trim = trimB; m_clip = clipB;
                settle();
            }

            [[nodiscard]] bool tailActive() const override { return m_tail; }

        private:
            struct Coef { double a0 = 0.0, a1 = 0.0, a2 = 0.0, b1 = 0.0, b2 = 0.0; };
            struct Stage { double s1 = 0.0, s2 = 0.0; };
            struct Chan { std::array<Stage, 4> st{}; double iir = 0.0; Stage fixA, fixB; Oversample2x::Chan os; };

            static bool sameCoef(const Coef& x, const Coef& y) { return x.a0 == y.a0 && x.a1 == y.a1 && x.a2 == y.a2 && x.b1 == y.b1 && x.b2 == y.b2; }
            static double sane(const float v)
            {
                const double x = v;
                return std::fabs(x) <= 1e3 ? x : (std::fabs(x) > 1e3 ? std::copysign(1e3, x) : 0.0);   // NaN fails both tests and reads as 0
            }
            static double clip1(const double x) { return x > 1.0 ? 1.0 : (x < -1.0 ? -1.0 : x); }
            // one transposed direct form II step, the output clipped at +-1 as upstream does on the filter stages
            static double biquad(Stage& s, const double x, const Coef& c)
            {
                const double out = clip1(x * c.a0 + s.s1);
                s.s1 = x * c.a1 - out * c.b1 + s.s2;
                s.s2 = x * c.a2 - out * c.b2;
                return out;
            }

            double channel(Chan& ch, double x, const Coef& c, const double inTrim, const double outTrim, const double trim, const double back,
                           const double wA, const double wB, const double wC, const double wD, const double iirAmount, const double osW)
            {
                const double overallDry = x;
                x *= inTrim;
                if(osW > 0.0) { const double plain = clip1(x), up = ch.os.run(x, clip1); x = osW >= 1.0 ? up : plain + (up - plain) * osW; }
                else x = clip1(x);
                x *= trim;
                x *= back;
                x = biquad(ch.st[0], x, c);
                double dry = x;
                if(wB > 0.0) { x *= back; x = dry = biquad(ch.st[1], x, c) * wB + dry * (1.0 - wB); }
                if(wC > 0.0) { x *= back; x = dry = biquad(ch.st[2], x, c) * wC + dry * (1.0 - wC); }
                if(wD > 0.0) { x *= back; x = dry = biquad(ch.st[3], x, c) * wD + dry * (1.0 - wD); }
                x *= back;
                // op-amp stage: the slow high-pass, the two fixed low-passes around a soft 5th-power curve, the output gain
                ch.iir = ch.iir * (1.0 - iirAmount) + x * iirAmount;
                x -= ch.iir;
                x = fixed(ch.fixA, x);
                x = clip1(x);
                const double x2 = x * x;
                x -= x2 * x2 * x * 0.1768;
                x = fixed(ch.fixB, x);
                x *= outTrim;
                if(wA != 1.0) x = x * wA + overallDry * (1.0 - wA);
                return x;
            }
            double fixed(Stage& s, const double x) const
            {
                const double out = x * m_fix.a0 + s.s1;
                s.s1 = x * m_fix.a1 - out * m_fix.b1 + s.s2;
                s.s2 = x * m_fix.a2 - out * m_fix.b2;
                return out;
            }

            // Once the state is below -140 dB it is zeroed and the processor may sleep (the ring of an 8-pole at 78 Hz ends in a second or so).
            void settle()
            {
                double peak = 0.0;
                for(const Chan& c : m_ch)
                {
                    for(const Stage& s : c.st) peak = std::max({peak, std::fabs(s.s1), std::fabs(s.s2)});
                    peak = std::max({peak, std::fabs(c.fixA.s1), std::fabs(c.fixA.s2), std::fabs(c.fixB.s1), std::fabs(c.fixB.s2), std::fabs(c.iir)});
                }
                if(peak < 1e-7) { for(auto& c : m_ch) c = Chan{}; m_tail = false; }
                else m_tail = true;
            }

            static Coef lowpass(const double freq, const double reso)
            {
                const double K = std::tan(3.14159265358979323846 * freq), norm = 1.0 / (1.0 + K / reso + K * K);
                Coef c;
                c.a0 = K * K * norm; c.a1 = 2.0 * c.a0; c.a2 = c.a0;
                c.b1 = 2.0 * (K * K - 1.0) * norm; c.b2 = (1.0 - K / reso + K * K) * norm;
                return c;
            }

            void design()
            {
                const double input = double(m_values[filterInput]) / 100.0, output = double(m_values[filterOutput]) / 100.0;
                const double cutoff = double(m_values[filterCutoff]) / 100.0, poles = double(m_values[filterPoles]) / 100.0;
                const double freq = std::min(0.49, (cutoff * cutoff * cutoff * 18930.0) / m_rate + 0.00162);
                m_coefTarget = lowpass(freq, 0.7071);
                m_clipTarget = 1.212 - ((1.0 - cutoff) * 0.496);
                m_trimTarget = 0.1 + 3.712 * freq;
                m_inTrimTarget = input * 10.0; m_inTrimTarget *= m_inTrimTarget; m_inTrimTarget *= m_inTrimTarget;
                m_outTrimTarget = output * 10.0;
                m_wetTarget = poles * poles;
                m_osTarget = m_values[filterInput] > filterParams[filterInput].def;
                m_iirAmount = 0.00069 / (m_rate / 44100.0);
                m_fix = lowpass(std::min(0.49, 15500.0 / m_rate), 0.935);
            }

            std::array<float, 4> m_values{filterParams[0].def, filterParams[1].def, filterParams[2].def, filterParams[3].def};
            double m_rate = 44100.0, m_iirAmount = 0.00069;
            Coef m_coef, m_coefTarget, m_fix;
            double m_inTrim = 1.0, m_inTrimTarget = 1.0, m_outTrim = 10.0, m_outTrimTarget = 10.0, m_wet = 0.25, m_wetTarget = 0.25;
            double m_trim = 0.3, m_trimTarget = 0.3, m_clip = 1.0, m_clipTarget = 1.0;
            static constexpr double osStep = 1.0 / 64.0;   // the 2x fade: 64 samples from the plain clip to the 2x clip and back
            bool m_tail = false, m_osTarget = false;
            double m_osW = 0.0;
            std::array<Chan, 2> m_ch{};
        };
    }
}
