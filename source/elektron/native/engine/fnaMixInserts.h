#pragma once
// Insert kinds (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) sections 5, 6 and 13, milestones M16, M21 and M22): Comp, EQ3, Sat, Gate, Clipper, Transient, Sub Boost, Bite and Body. Each is a registry row of role Insert and
// runs in place on the stereo sum of a bus, in a list of up to three slots per bus (MixGraph::setInsertKind), and (M22) on a track after its channel strip, in a list of up to two
// slots per track (MixGraph::setTrackInsertKind; the mono track signal runs as a stereo pair with a copy). Later milestones append kinds to the same lists.
//   * Comp  = the Airwindows ButterComp2 port of the channel strip (fnaMixStrip.h), one instance per channel (ButterComp2 is not stereo-linked upstream). Port change
//             against the strip: the slow-recovery term reads the output 4 samples back (ChannelStrip::setOutputLag, 3.8e-3 off upstream) so two channels fit the budget.
//   * EQ3   = the channel strip's Zavalishin TPT low shelf (100 Hz), bell and high shelf (8 kHz), one instance per channel.
//   * Sat   = our port of Airwindows PurestDrive (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md "Airwindows code (MIT)"; the
//             upstream *Proc.cpp is vendored for the port test only, engine/third_party/airwindows/). Same maths as the double path. Port changes:
//             polynomial sin instead of libm (the saturated sample is clamped to +/-pi/2, where upstream's sin folds back), float state, the drive
//             glides over the block, no 32-bit dither and no tiny-noise injection (the graph stays float).
//   * Gate  = a textbook downward gate (own code): linked peak detector, 4 dB hysteresis, attack / release gain smoothing, Range 0 dB = off.
//   * Clipper = our port of Airwindows ClipOnly2 (Chris Johnson, MIT; same upstream commit; vendored test-only): a clip at 0.955 (-0.2 dB) whose over-shoots are
//             softened by a one-pole recursion against the next sample, so the corner is rounded without a table or a filter. No knob. It delays the signal by
//             one sample at any rate, reported by latency() (upstream's comment says "samples equal to one 44.1k sample", but its shift loop reads the element it
//             just wrote, so the line collapses to one sample for every spacing; the port keeps the behaviour, not the dead buffer). Port changes: float state, a non-finite sample reads as 0,
//             no 32-bit dither (upstream has it commented out; the graph stays float).
//   * Sub Boost = our port of Airwindows FathomFive (Chris Johnson, MIT; same upstream commit; vendored test-only): a zero-crossing flip-flop makes an octave-down square from the input,
//             scaled by a one-pole follower of it (Sub), mixed with the input (Root) into a cubic-limited integrator with a DC blocker and two one-poles (Freq sets all their corners); the
//             result is added to the dry signal (upstream's Dry/Wet at 0.5; the slot Mix blends the rest). Port changes: no 32-bit dither and no tiny-noise injection (silence stays
//             silence: the DC blocker leaves an exact 0 alone), a non-finite sample reads as 0, tiny state flushed. No latency.
//   * Bite = our port of the Skronk knob of Airwindows Mastering2 (Chris Johnson, MIT; same upstream commit; vendored test-only). Skronk is the D knob: it sets the density of the
//             mid band (a "zoom": a sine curve blended in above centre, the opposite below) and moves the two crossovers (mid / bass, bass / sub). Heard: Amount above 0 lifts the
//             highs and lowers the lows, below 0 does the reverse (measured in fnaBusInsertTest).
//             The band split is Mastering2's own: an Air3 treble split, then a Kalman low pass for the bass (crossover 0.35 - D * 0.25) and one for the sub (0.45 + D * 0.25), both
//             one per channel. The treble, bass and sub bands are added back at unity; with Skronk centred the sum is the input. `Mastering2Bands` holds the whole split and also the Girth
//             (bass and sub) zoom that M25 (Body) switches on; Bite keeps Girth centred. Port changes: no Sidepass, Glue (Sinew), Scope, Drive, ClipOnly2 or dither stages (those are other
//             knobs and stages of Mastering2), double state instead of long double, a non-finite sample reads as 0, no tiny-noise injection, tiny state flushed. No latency.
//   * Body = the Girth knob (E) of the same Mastering2 on the same `Mastering2Bands` split, Skronk centred. Girth sets the density of the bass band (a zoom, as Skronk does for the
//             mid band) and the gain of the sub band. One Amount knob -100..100 % = E 0..1; 0 is centred and neutral. Port changes as for Bite. No latency.
//   * Transient = our port of Airwindows Point (Chris Johnson, MIT; same upstream commit; vendored test-only): a fast and a slow envelope follower of the absolute level; their
//             ratio (fast / slow) scales the signal, so an attack is lifted and a decay is pulled down (Amount above 0) or the other way round (Amount below 0). Upstream
//             alternates two follower pairs per sample (fpFlip), so each pair sees every other sample; the port keeps that. Port changes: float state is double as upstream,
//             reciprocals instead of divisions, the factor is held to 0..16 (+24 dB; upstream is unbounded at Amount 100 %), Level glides over the block, no 32-bit dither
//             and no tiny-noise injection (silence stays silence), a non-finite sample reads as 0. No latency.
// The slot wrapper (ProcessorSlot) owns bypass and parallel Mix; every kind reports `neutral()` so a flat setting costs nothing. Parameter values are
// in real units (the registry rows give the ranges). No allocation, locks, I/O or libm per sample in process().
#include "fnaMixProcessor.h"
#include "fnaMixStrip.h"
#include "fnaMixSumming.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertComp = 14, kindInsertEq = 15, kindInsertSat = 16, kindInsertGate = 17, kindInsertClipper = 18, kindInsertTransient = 19, kindInsertSubBoost = 20, kindInsertBite = 21, kindInsertBody = 22;
        inline constexpr uint32_t clipperLatency = 1;   // ClipOnly2's delay: one sample at any rate (see InsertClipper)
        // G3c insert slot caps. The browser and phone (WebAssembly): 6 per bus, 4 per track (M22: after the channel strip). The desktop plug-in: 32 each,
        // effectively unlimited; the slot arrays are preallocated at these sizes and a processor is built off the audio thread (MixStash), so the callback
        // never allocates. The web model (web/fna-mixer-model.js insertCap) and the JUCE host model (engine/core/fnaMixerModel.h) use the same numbers.
#if defined(__EMSCRIPTEN__)
        inline constexpr size_t maxBusInserts = 6;
        inline constexpr size_t maxTrackInserts = 4;
#else
        inline constexpr size_t maxBusInserts = 32;
        inline constexpr size_t maxTrackInserts = 32;
#endif

        inline constexpr std::array<ParamSpec, 1> insertCompParams{{
            {0, "comp", 0, 100, 40, 0.0f, ParamSpec::Lin},
        }};
        inline constexpr std::array<ParamSpec, 4> insertEqParams{{
            {0, "low", -15, 15, 0, 0.0f, ParamSpec::Db},
            {1, "mid", -15, 15, 0, 0.0f, ParamSpec::Db},
            {2, "midFreq", 300, 5000, 1000, 0.0f, ParamSpec::Log},
            {3, "high", -15, 15, 0, 0.0f, ParamSpec::Db},
        }};
        inline constexpr std::array<ParamSpec, 1> insertSatParams{{
            {0, "drive", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};
        inline constexpr std::array<ParamSpec, 4> insertGateParams{{
            {0, "threshold", -80 + mixLiftDb, mixLiftDb, -59 + mixLiftDb, 0.0f, ParamSpec::Db},   // gain staging: -45 at the old -10 dBFS track level, -59 at the internal level; normal levels (2026-11-01): a mix-level number, range and default up by mixLiftDb (-67.96..+12.04, -46.96), the same reach
            {1, "range", -80, 0, -40, 0.0f, ParamSpec::Db},
            {2, "attack", 0.1f, 50, 1, 0.0f, ParamSpec::Log},
            {3, "release", 10, 1000, 150, 0.0f, ParamSpec::Log},
        }};
        // Point's A, B and C: Level = A * 24 - 12 dB, Amount = (B * 2 - 1) * 100 %, Speed = C * 100 %. Amount 0 is not an exact bypass upstream (1.001 on the slow follower), the port calls it neutral.
        inline constexpr std::array<ParamSpec, 3> insertTransientParams{{
            {0, "amount", -100, 100, 50, 0.0f, ParamSpec::Lin},
            {1, "speed", 0, 100, 50, 0.0f, ParamSpec::Lin},
            {2, "level", -12, 12, 0, 0.0f, ParamSpec::Db},
        }};

        // FathomFive's A (Root), B (SubOctave) and C (Frequency), each 0..1 upstream, as percent. Its D (dry/wet) is fixed at 0.5 (dry 1, wet 1: the bass is added to the signal); the slot Mix blends the rest.
        inline constexpr std::array<ParamSpec, 3> insertSubBoostParams{{
            {0, "root", 0, 100, 0, 0.0f, ParamSpec::Lin},
            {1, "sub", 0, 100, 6, 0.0f, ParamSpec::Lin},
            {2, "freq", 0, 100, 50, 0.0f, ParamSpec::Lin},
        }};

        // Mastering2's D (Skronk) as -100..100 %: D = 0.5 + amount / 200, so 0 is centred (the sum of the bands is the input) and the port calls it neutral.
        inline constexpr std::array<ParamSpec, 1> insertBiteParams{{
            {0, "amount", -100, 100, 40, 0.0f, ParamSpec::Lin},
        }};

        // Mastering2's E (Girth) as -100..100 %: E = 0.5 + amount / 200, so 0 is centred.
        inline constexpr std::array<ParamSpec, 1> insertBodyParams{{
            {0, "amount", -100, 100, 40, 0.0f, ParamSpec::Lin},
        }};

        inline float clampToRow(const ParamSpec* rows, const size_t count, const uint16_t id, const float value, bool& known)
        {
            known = false;
            for(size_t i = 0; i < count; ++i)
                if(rows[i].id == id) { known = true; return std::clamp(value, rows[i].min, rows[i].max); }
            return 0.0f;
        }

        // Comp: ButterComp2 per channel.
        class InsertComp final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate;
                for(auto& s : m_strip) { s.prepare(rate); s.setOutputLag(4); s.set(stripComp, m_comp, 1); }
                return true;
            }
            void reset() override { for(auto& s : m_strip) s.reset(); }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertCompParams.data(), insertCompParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_comp = v;
                for(auto& s : m_strip) s.set(stripComp, v, 1);
            }
            void process(float* l, float* r, const uint32_t n) override { m_strip[0].process(l, n); m_strip[1].process(r, n); }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_comp == 0.0f; }
            float gainReduction() const override { return std::min(m_strip[0].compMinGain(), m_strip[1].compMinGain()); }   // G4 meter
        private:
            ChannelStrip m_strip[2];
            double m_rate = 44100.0;
            float m_comp = insertCompParams[0].def;
        };

        // EQ3: the strip's three TPT sections per channel.
        class InsertEq final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                for(auto& s : m_strip) { s.prepare(rate); apply(s); }
                return true;
            }
            void reset() override { for(auto& s : m_strip) s.reset(); }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertEqParams.data(), insertEqParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_values[id] = v;
                for(auto& s : m_strip) s.set(stripId(id), v, 1);
            }
            void process(float* l, float* r, const uint32_t n) override { m_strip[0].process(l, n); m_strip[1].process(r, n); }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_values[0] == 0.0f && m_values[1] == 0.0f && m_values[3] == 0.0f; }
        private:
            static uint32_t stripId(const uint16_t id) { return id == 0 ? stripLow : id == 1 ? stripMid : id == 2 ? stripMidFreq : stripHigh; }
            void apply(ChannelStrip& s) const { for(uint16_t i = 0; i < 4; ++i) s.set(stripId(i), m_values[i], 1); }
            ChannelStrip m_strip[2];
            std::array<float, 4> m_values{0.0f, 0.0f, 1000.0f, 0.0f};
        };

        // Sat: PurestDrive. apply = |previous + sin(x)| / 2 * intensity; out = x (1 - apply) + sin(x) apply; previous = sin(x).
        class InsertSat final : public MixProcessor
        {
        public:
            bool prepare(const double, const uint32_t) override { reset(); m_cur = m_target; return true; }
            void reset() override { m_prev[0] = m_prev[1] = 0.0f; }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertSatParams.data(), insertSatParams.size(), id, value, known);
                if(known && std::isfinite(value)) m_target = v * 0.01f;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const float step = (m_target - m_cur) / float(n ? n : 1);
                float cur = m_cur, pl = m_prev[0], pr = m_prev[1];
                for(uint32_t i = 0; i < n; ++i)
                {
                    cur += step;
                    const float xl = l[i], xr = r[i];
                    const float sl = shape(xl), sr = shape(xr);
                    const float al = std::fabs(pl + sl) * 0.5f * cur, ar = std::fabs(pr + sr) * 0.5f * cur;
                    l[i] = xl * (1.0f - al) + sl * al;
                    r[i] = xr * (1.0f - ar) + sr * ar;
                    pl = sl; pr = sr;
                }
                m_cur = n ? m_target : m_cur;
                m_prev[0] = std::fabs(pl) < 1e-20f ? 0.0f : pl;
                m_prev[1] = std::fabs(pr) < 1e-20f ? 0.0f : pr;
            }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_target == 0.0f && m_cur == 0.0f; }
        private:
            // sin(x) with x clamped to +/-pi/2 (upstream folds beyond; the design keeps the shaper monotone). A non-finite sample reads as 0.
            static float shape(const float x)
            {
                if(!(std::fabs(x) <= 1e30f)) return 0.0f;
                const float t = std::clamp(x, -summing::halfPi, summing::halfPi);
                return t * summing::sincOfSquare(t * t);
            }
            float m_target = insertSatParams[0].def * 0.01f, m_cur = 0.0f;
            float m_prev[2] = {0.0f, 0.0f};
        };

        // Gate: linked peak detector (instant attack, 20 ms-ish fall), opens above the threshold and closes 4 dB under it, the gain glides to 1 or to Range.
        class InsertGate final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_fall = float(std::exp(-1.0 / (0.020 * m_rate)));
                design();
                reset();
                return true;
            }
            void reset() override { m_env = 0.0f; m_gain = 1.0f; m_open = false; }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertGateParams.data(), insertGateParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_values[id] = v;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                float env = m_env, gain = m_gain;
                bool open = m_open;
                const float fall = m_fall, thrOpen = m_thrOpen, thrClose = m_thrClose, floorGain = m_floor, ca = m_attackCoef, cr = m_releaseCoef;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float level = std::max(std::fabs(l[i]), std::fabs(r[i]));
                    env = level > env ? level : env * fall;
                    if(open) { if(env < thrClose) open = false; }
                    else if(env > thrOpen) open = true;
                    const float target = open ? 1.0f : floorGain;
                    gain += (target - gain) * (target > gain ? ca : cr);
                    l[i] *= gain; r[i] *= gain;
                }
                m_env = env < 1e-20f ? 0.0f : env;
                m_gain = gain; m_open = open;
            }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_values[1] == 0.0f; }
            float gainReduction() const override { return m_gain; }   // G4 meter: the gate's gain at the end of the block
        private:
            void design()
            {
                // The threshold is a mix-level number (normal levels, 2026-11-01): the gate runs on the mix-level signal it reads against.
                m_thrOpen = std::pow(10.0f, m_values[0] * 0.05f);
                m_thrClose = std::pow(10.0f, (m_values[0] - 4.0f) * 0.05f);
                m_floor = std::pow(10.0f, m_values[1] * 0.05f);
                m_attackCoef = 1.0f - float(std::exp(-1.0 / (double(m_values[2]) * 0.001 * m_rate)));
                m_releaseCoef = 1.0f - float(std::exp(-1.0 / (double(m_values[3]) * 0.001 * m_rate)));
            }
            double m_rate = 44100.0;
            std::array<float, 4> m_values{insertGateParams[0].def, insertGateParams[1].def, insertGateParams[2].def, insertGateParams[3].def};
            float m_thrOpen = 0.0f, m_thrClose = 0.0f, m_floor = 1.0f, m_attackCoef = 1.0f, m_releaseCoef = 1.0f, m_fall = 0.0f;
            float m_env = 0.0f, m_gain = 1.0f;
            bool m_open = false;
        };

        // Clipper: a hard clip at +-0.9549925859 (ClipOnly2's ceiling) with first-order antiderivative anti-aliasing (ADAA; our own code from the published method,
        // Parker / Esqueda / Bilbao 2016). Upstream's ClipOnly2 rounded the corner over one sample at the host rate and was the one registry stage audible from a 5 kHz
        // tone (docs/PERFORMANCE.md "Aliasing audit"); that rounding is gone, the ceiling is the same. For the pair of samples (p, c) the ADAA value is the average of
        // the clip over the straight line between them, A(p, c) = (F(c) - F(p)) / (c - p) with F the antiderivative of the clip (x^2 / 2 inside, T |x| - T^2 / 2 beyond;
        // the clipped midpoint when the step is tiny). A sits half a sample between the two, so the output for the sample one step back is the average of its two pairs,
        // y[n] = (A(x[n-2], x[n-1]) + A(x[n-1], x[n])) / 2, an average of clipped values: the ceiling can never be exceeded. In the linear region that average is a
        // [1 2 1] / 4 smoothing (it would roll the highs off), so while the three samples are all inside the ceiling the output is the middle one unchanged: below the ceiling the
        // stage is a pure one-sample delay, bit for bit as before (latency 1 at every rate, level untouched). Measured on a hot tone (direct DFT, worst bin outside the
        // harmonics) it folds 10 to 18 dB less than a plain clamp between 3 and 7 kHz; a clipped run above about 10 kHz is softer, as the smoothing implies (hot signals only).
        // Variants that were measured and dropped: the pair alone (half a sample early, 8 dB worse at 5 kHz), the delayed sample minus the averaged overshoot (overshot the
        // ceiling by up to 8 dB at 15 kHz). Input is held to +-4 and a non-finite sample reads as 0. State per channel: the last sample, the last pair's value and two inside flags.
        class InsertClipper final : public MixProcessor
        {
        public:
            bool prepare(const double, const uint32_t) override { reset(); return true; }
            void reset() override { m_side[0] = Side{}; m_side[1] = Side{}; }
            void setParam(const uint16_t, const float) override {}
            void process(float* l, float* r, const uint32_t n) override
            {
                for(uint32_t i = 0; i < n; ++i) { l[i] = tick(m_side[0], l[i]); r[i] = tick(m_side[1], r[i]); }
            }
            uint32_t latency() const override { return clipperLatency; }
            bool tailActive() const override { return false; }
            bool neutral() const override { return false; }
        private:
            static constexpr double ceiling = 0.9549925859;
            struct Side { float last = 0.0f; double prevA = 0.0; bool in2 = true, in1 = true; };
            static double antiderivative(const double x) { const double a = std::fabs(x); return a <= ceiling ? 0.5 * a * a : ceiling * a - 0.5 * ceiling * ceiling; }
            static double clipped(const double x) { return x > ceiling ? ceiling : (x < -ceiling ? -ceiling : x); }
            static double pair(const double p, const double c, const bool inside)
            {
                if(inside) return 0.5 * (p + c);
                const double d = c - p;
                return std::fabs(d) < 1e-7 ? clipped(0.5 * (p + c)) : (antiderivative(c) - antiderivative(p)) / d;
            }
            static float tick(Side& s, float x)
            {
                if(!(std::fabs(x) <= 4.0f)) x = std::isfinite(x) ? (x > 0 ? 4.0f : -4.0f) : 0.0f;
                const bool inN = std::fabs(double(x)) <= ceiling;
                const double cur = pair(double(s.last), double(x), s.in1 && inN);
                const float out = (s.in2 && s.in1 && inN) ? s.last : float(0.5 * (s.prevA + cur));   // all three inside: the delayed sample, exact
                s.prevA = cur;
                s.in2 = s.in1; s.in1 = inN;
                s.last = std::fabs(x) < 1e-20f ? 0.0f : x;
                return out;
            }
            Side m_side[2];
        };

        // Transient: Point per channel pair. Two follower pairs (A on even samples, B on odd) of nib (fast) and nob (slow); factor = nib / nob of the pair that ran.
        class InsertTransient final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_scale = rate > 0 ? rate / 44100.0 : 1.0;
                design();
                reset();
                m_gain = m_gainTarget;
                return true;
            }
            void reset() override { m_state = State{}; m_flip = true; m_factor = 1.0; }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertTransientParams.data(), insertTransientParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_values[id] = v;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const double step = (m_gainTarget - m_gain) / double(n ? n : 1);
                double gain = m_gain, factor = m_factor;
                bool flip = m_flip;
                State s = m_state;
                for(uint32_t i = 0; i < n; ++i)
                {
                    gain += step;
                    const double xl = sample(l[i]) * gain, xr = sample(r[i]) * gain;
                    double* nib = flip ? s.nibA : s.nibB;
                    double* nob = flip ? s.nobA : s.nobB;
                    nib[0] = (nib[0] + std::fabs(xl) * m_nibMul) * m_nibKeep;
                    nob[0] = (nob[0] + std::fabs(xl) * m_nobMul) * m_nobKeep;
                    if(nob[0] > 0.0) factor = nib[0] / nob[0];
                    l[i] = float(xl * std::min(factor, 16.0));
                    nib[1] = (nib[1] + std::fabs(xr) * m_nibMul) * m_nibKeep;
                    nob[1] = (nob[1] + std::fabs(xr) * m_nobMul) * m_nobKeep;
                    if(nob[1] > 0.0) factor = nib[1] / nob[1];
                    r[i] = float(xr * std::min(factor, 16.0));
                    flip = !flip;
                }
                m_gain = n ? m_gainTarget : m_gain;
                for(double* v : {&s.nibA[0], &s.nibA[1], &s.nobA[0], &s.nobA[1], &s.nibB[0], &s.nibB[1], &s.nobB[0], &s.nobB[1]}) if(*v < 1e-30 * double(wordToMix)) *v = 0.0;
                m_state = s; m_factor = factor; m_flip = flip;
            }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_values[0] == 0.0f && m_values[2] == 0.0f; }
        private:
            struct State { double nibA[2] = {0, 0}, nobA[2] = {0, 0}, nibB[2] = {0, 0}, nobB[2] = {0, 0}; };
            static double sample(const float x) { return std::fabs(x) <= 1e30f ? double(x) : 0.0; }
            void design()
            {
                const double b = double(m_values[0]) * 0.01, c = double(m_values[1]) * 0.01;
                double nibDiv = 1.0 / std::pow(c + 0.2, 7.0) / m_scale, nobDiv;
                if(b > 0.0) nobDiv = nibDiv / (1.001 - b); else nobDiv = nibDiv * (1.001 - std::pow(b * 0.75, 2.0));
                m_nibMul = 1.0 / nibDiv; m_nibKeep = 1.0 / (1.0 + 1.0 / nibDiv);
                m_nobMul = 1.0 / nobDiv; m_nobKeep = 1.0 / (1.0 + 1.0 / nobDiv);
                m_gainTarget = std::pow(10.0, double(m_values[2]) * 0.05);
            }
            double m_scale = 1.0, m_nibMul = 1.0, m_nibKeep = 0.5, m_nobMul = 1.0, m_nobKeep = 0.5, m_gain = 1.0, m_gainTarget = 1.0, m_factor = 1.0;
            std::array<float, 3> m_values{insertTransientParams[0].def, insertTransientParams[1].def, insertTransientParams[2].def};
            State m_state;
            bool m_flip = true;
        };
        // Sub Boost: FathomFive per channel. A zero-crossing flip-flop halves the rate of the input (an octave down square), shaped by a one-pole of the input; a cubic-limited
        // integrator, a DC blocker and two more one-poles make the bass that is added to the dry signal.
        class InsertSubBoost final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override
            {
                m_rate = rate > 0 ? rate : 44100.0;
                design();
                reset();
                return true;
            }
            void reset() override { m_side[0] = Side{}; m_side[1] = Side{}; }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertSubBoostParams.data(), insertSubBoostParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_values[id] = v;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                run(l, r, n);
            }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_values[0] == 0.0f && m_values[1] == 0.0f; }
        private:
            struct Side { bool wasNegative = false, subOctave = false; double a = 0, b = 0, c = 0, d = 0; };
            // Both channels in one loop: each channel's chain is a serial dependency, so the two run side by side.
            void run(float* xl, float* xr, const uint32_t n)
            {
                const double eq = m_eq, keep = 1.0 - m_eq, dcblock = m_dcblock, trim = m_trim, root = m_root, sub = m_sub;
                Side l = m_side[0], r = m_side[1];
                auto step = [&](Side& s, float& x) {
                    const double in = std::fabs(x) <= 1e30f ? double(x) : 0.0;
                    if(in > 0) { if(s.wasNegative) s.subOctave = !s.subOctave; s.wasNegative = false; } else s.wasNegative = true;
                    s.d = s.d * keep + in * eq;
                    const double rect = std::fabs(s.d) * sub;
                    const double t = (s.subOctave ? rect : -rect) + in * root;
                    s.a += t * eq;
                    s.a -= s.a * s.a * s.a * eq;
                    if(s.a > 0) s.a -= dcblock; else if(s.a < 0) s.a += dcblock;   // upstream also steps an exact 0 up; with its noise injection gone that would be a constant buzz
                    s.b = s.b * keep + s.a * trim * eq;
                    s.c = s.c * keep + s.b * eq;
                    x = float(in + s.c);
                };
                for(uint32_t i = 0; i < n; ++i) { step(l, xl[i]); step(r, xr[i]); }
                for(Side* s : {&l, &r}) for(double* v : {&s->a, &s->b, &s->c, &s->d}) if(std::fabs(*v) < 1e-30) *v = 0.0;
                m_side[0] = l; m_side[1] = r;
            }
            void design()
            {
                const double f = double(m_values[2]) * 0.01;
                m_eq = 0.01 + (f * f * f * f / m_rate) * 32000.0;
                m_dcblock = m_eq / 320.0;
                m_trim = 0.01 / m_eq + 1.0;
                m_root = double(m_values[0]) * 0.01;
                m_sub = double(m_values[1]) * 0.01;
            }
            double m_rate = 44100.0, m_eq = 0.05, m_dcblock = 0.0, m_trim = 1.0, m_root = 1.0, m_sub = 0.5;
            std::array<float, 3> m_values{insertSubBoostParams[0].def, insertSubBoostParams[1].def, insertSubBoostParams[2].def};
            Side m_side[2];
        };
        // The band split of Airwindows Mastering2 (Air3, then two Kalman low passes) with the density ("zoom") of the mid band (Skronk) and of the bass and sub bands (Girth).
        // 0 leaves a band as it is. The treble band is added back at unity (Scope centred).
        class Mastering2Bands
        {
        public:
            void prepare(const double rate)
            {
                const double scale = rate > 0 ? rate / 44100.0 : 1.0;
                m_airMax = 0.3 * std::sqrt(scale);
                m_airK = 0.457 - 0.017 * scale;
                reset();
            }
            void reset() { m_air[0] = Air{}; m_air[1] = Air{}; m_mid[0] = m_mid[1] = m_sub[0] = m_sub[1] = Kal{}; }
            // skronk, girth: the upstream D and E knobs, 0..1 (0.5 centred).
            void design(const double skronk, const double girth)
            {
                m_midZoom = skronk - 0.5;
                m_midGain = m_midZoom * std::fabs(m_midZoom) + 1.0;
                m_kalMid = 0.35 - skronk * 0.25;
                m_kalSub = 0.45 + skronk * 0.25;
                m_bassZoom = girth * 0.5 - 0.25;
                m_bassGain = -m_bassZoom * std::fabs(m_bassZoom) + 1.0;
                m_subGain = std::max(1.0, (girth * 0.25 - 0.125) + 1.0);
            }
            void process(float* xl, float* xr, const uint32_t n)
            {
                for(uint32_t i = 0; i < n; ++i)
                {
                    xl[i] = float(step(0, std::fabs(xl[i]) <= 1e30f ? double(xl[i]) : 0.0));
                    xr[i] = float(step(1, std::fabs(xr[i]) <= 1e30f ? double(xr[i]) : 0.0));
                }
                for(int c = 0; c < 2; ++c)
                {
                    for(double* v : {&m_air[c].pv[0], &m_air[c].pv[1], &m_air[c].pv[2], &m_air[c].pv[3], &m_air[c].gnd, &m_air[c].gain}) flush(*v);
                    for(Kal* k : {&m_mid[c], &m_sub[c]}) for(double* v : {&k->ps[0], &k->ps[1], &k->ps[2], &k->sl[0], &k->sl[1], &k->sl[2], &k->ac[0], &k->ac[1], &k->ac[2], &k->gain, &k->out, &k->avg}) flush(*v);
                }
            }
        private:
            struct Air { double pv[4] = {0, 0, 0, 0}, gnd = 0, gain = 0; };
            struct Kal { double ps[3] = {0, 0, 0}, sl[3] = {0, 0, 0}, ac[3] = {0, 0, 0}, gain = 0, out = 0, avg = 0; };
            static void flush(double& v) { if(std::fabs(v) < 1e-30) v = 0.0; }
            // One Kalman low pass: x in, the low band out (the caller subtracts it from x).
            static double kalman(Kal& k, const double x, const double f)
            {
                k.sl[2] += k.ps[2] - k.ps[1]; k.sl[2] *= 0.5;
                k.sl[1] += k.ps[1] - k.ps[0]; k.sl[1] *= 0.5;
                k.sl[0] += k.ps[0] - x; k.sl[0] *= 0.5;
                k.ac[1] += k.sl[2] - k.sl[1]; k.ac[1] *= 0.5;
                k.ac[0] += k.sl[1] - k.sl[0]; k.ac[0] *= 0.5;
                k.ac[2] += k.ac[1] - k.ac[0]; k.ac[2] *= 0.5;
                k.out += k.ps[0] + k.sl[1] + k.ac[2]; k.out *= 0.5;
                k.gain += std::fabs(x - k.out) * f * 8.0; k.gain *= 0.5;
                if(k.gain > f * 0.5) k.gain = f * 0.5;
                k.out += x * (1.0 - (0.68 + f * 0.157));
                k.ps[2] = k.ps[1]; k.ps[1] = k.ps[0];
                k.ps[0] = k.gain * k.out + (1.0 - k.gain) * x;
                const double low = (k.out + k.avg) * 0.5;
                k.avg = k.out;
                return low;
            }
            static double zoom(double v, const double z)
            {
                if(z > 0.0)
                {
                    const double closer = std::clamp(v * 1.57079633, -1.57079633, 1.57079633);
                    v = v * (1.0 - z) + std::sin(closer) * z;
                }
                if(z < 0.0)
                {
                    double farther = std::fabs(v) * 1.57079633;
                    farther = farther > 1.57079633 ? 1.0 : 1.0 - std::cos(farther);
                    if(v > 0.0) v = v * (1.0 + z) - farther * z * 1.57079633;
                    if(v < 0.0) v = v * (1.0 + z) + farther * z * 1.57079633;
                }
                return v;
            }
            double step(const int c, const double dry)
            {
                Air& a = m_air[c];
                const double s4 = a.pv[3] - a.pv[2], s3 = a.pv[2] - a.pv[1], s2 = a.pv[1] - a.pv[0], s1 = a.pv[0] - dry;
                const double c3 = s4 - s3, c2 = s3 - s2, c1 = s2 - s1;
                const double d2 = c3 - c2, d1 = c2 - c1;
                const double out = -(a.pv[0] + s3 + d2 - ((d2 + d1) * 0.5));
                a.gain = a.gain * 0.5 + std::fabs(dry - out) * 0.5;
                if(a.gain > m_airMax) a.gain = m_airMax;
                a.pv[3] = a.pv[2]; a.pv[2] = a.pv[1]; a.pv[1] = a.pv[0]; a.pv[0] = a.gain * out + dry;
                double mid = dry - ((out * 0.5) + dry * m_airK);
                const double airMid = mid;
                mid = (mid + a.gnd) * 0.5; a.gnd = airMid;
                const double treble = dry - mid;
                double bass = kalman(m_mid[c], mid, m_kalMid);
                mid -= bass;
                const double sub = kalman(m_sub[c], bass, m_kalSub);
                bass -= sub;
                double y = sub * m_subGain;
                y += zoom(bass, m_bassZoom) * m_bassGain;
                y += zoom(mid, m_midZoom) * m_midGain;
                return y + treble;
            }
            double m_airMax = 0.3, m_airK = 0.44, m_midZoom = 0, m_midGain = 1, m_kalMid = 0.225, m_kalSub = 0.575, m_bassZoom = 0, m_bassGain = 1, m_subGain = 1;
            Air m_air[2];
            Kal m_mid[2], m_sub[2];
        };
        // Bite: the Skronk knob of Mastering2, Girth centred.
        class InsertBite final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override { m_bands.prepare(rate); design(); return true; }
            void reset() override { m_bands.reset(); }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertBiteParams.data(), insertBiteParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_amount = v;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override { m_bands.process(l, r, n); }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_amount == 0.0f; }
        private:
            void design() { m_bands.design(0.5 + double(m_amount) / 200.0, 0.5); }
            Mastering2Bands m_bands;
            float m_amount = insertBiteParams[0].def;
        };
        // Body: the Girth knob of Mastering2, Skronk centred.
        class InsertBody final : public MixProcessor
        {
        public:
            bool prepare(const double rate, const uint32_t) override { m_bands.prepare(rate); design(); return true; }
            void reset() override { m_bands.reset(); }
            void setParam(const uint16_t id, const float value) override
            {
                bool known = false;
                const float v = clampToRow(insertBodyParams.data(), insertBodyParams.size(), id, value, known);
                if(!known || !std::isfinite(value)) return;
                m_amount = v;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override { m_bands.process(l, r, n); }
            bool tailActive() const override { return false; }
            bool neutral() const override { return m_amount == 0.0f; }
        private:
            void design() { m_bands.design(0.5, 0.5 + double(m_amount) / 200.0); }
            Mastering2Bands m_bands;
            float m_amount = insertBodyParams[0].def;
        };
    }
}
