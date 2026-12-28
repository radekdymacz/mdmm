#pragma once
// The channel strip of one track (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 5, milestone M15): Trim -> HPF -> 3-band EQ -> Comp, mono, before the fader and
// pan. Every section is an exact bypass at its neutral value, and a flat strip returns before it touches a sample (bit-exact, cost 0).
// HPF and EQ are Zavalishin TPT state-variable filters in float (Simper's shelf and bell mixes of the SVF outputs); stable at low frequencies and
// when a coefficient changes under the signal. The comp is our port of the Airwindows ButterComp2 (Chris Johnson, MIT; upstream commit
// e68f75154ed0, docs/PROVENANCE.md "Airwindows code (MIT)"): the upstream *Proc.cpp is vendored for the port test only
// (engine/third_party/airwindows/); this file is written for the engine. Same maths as upstream's double path, one channel, with the knob
// mapping A = Comp (0..1), B = 0.5 (output 1.0), C = Comp Mix. Port changes (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 6): per-instance state (the upstream
// function-local `static` noise source is shared by all instances and dropped), no dither and no noise injection, coefficients are computed when
// a control changes, not per sample.
// No allocation, locks or I/O; the audio callback only calls process().
#include "fnaInternalLevel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        // Parameter ids of fna_mixer_strip and the `mixer-strip-set` command.
        enum StripId : uint32_t
        {
            stripTrim = 0,      // dB, -24..+24
            stripHpf = 1,       // Hz, 0 off, else 20..500
            stripLow = 2,       // dB, -15..+15, low shelf at 100 Hz
            stripMid = 3,       // dB, -15..+15, bell
            stripMidFreq = 4,   // Hz, 300..5000
            stripHigh = 5,      // dB, -15..+15, high shelf at 8 kHz
            stripComp = 6,      // percent, 0..100, 0 off
            stripCompMix = 7,   // percent, 0..100 (parallel)
            stripInvert = 8,    // 0 / 1 (P12): polarity invert of the track signal, a sign on the trim gain (before everything else on the strip)
            stripDistance = 9,  // percent, 0..100 (spatial depth: 0 near = neutral, 100 far; docs/MIXER.md "Spatial depth")
            stripHeight = 10,   // percent, -100..100 (spatial depth: a small brightness tilt, 0 = neutral)
            stripParamCount = 11
        };

        // Spatial depth (docs/MIXER.md "Spatial depth", Radek 2026-11-07). The recipe of the visualiser prototype's Space view that Radek liked, as data:
        // d = distance 0..1; level = 1 / (1 + spaceLevelSlope d) on the dry pair (far = -11.1 dB), the air low-pass at spaceAirNearHz (spaceAirFarHz / spaceAirNearHz)^d
        // (18 kHz near, 3 kHz far), the reverb send + spaceReverbSend d, all moving with a spaceSmoothSeconds glide. Height tilts a shelf at spaceHeightHz by up to
        // spaceHeightDb. The gain and the send live on the track's mix-graph edges (MixGraph::setTrackSpace), the air and the height here, before the fader and pan.
        namespace space
        {
            inline constexpr float levelSlope = 2.6f;
            inline constexpr float airNearHz = 18000.0f, airFarHz = 3000.0f;
            inline constexpr float reverbSend = 0.30f;      // the extra slot-1 send at full distance, as a factor of the panned gain (sendFactorOfKnob(70) ~ 0.30)
            inline constexpr float smoothSeconds = 0.03f;
            inline constexpr float heightHz = 5000.0f, heightDb = 3.0f;
            inline constexpr float fadeIn = 0.05f;           // the air filter fades in over the first 5 % of distance, so leaving 0 is not a step
            [[nodiscard]] inline float levelGain(const float d) { return 1.0f / (1.0f + levelSlope * std::clamp(d, 0.0f, 1.0f)); }
            [[nodiscard]] inline float sendFactor(const float d) { return reverbSend * std::clamp(d, 0.0f, 1.0f); }
        }

        struct StripRow { const char* name; float min, max, neutral; };
        inline const StripRow& stripRow(const uint32_t id)
        {
            static const StripRow rows[stripParamCount] = {
                {"trim", -24.0f, 24.0f, 0.0f}, {"hpf", 0.0f, 500.0f, 0.0f}, {"low", -15.0f, 15.0f, 0.0f}, {"mid", -15.0f, 15.0f, 0.0f},
                {"midFreq", 300.0f, 5000.0f, 1000.0f}, {"high", -15.0f, 15.0f, 0.0f}, {"comp", 0.0f, 100.0f, 0.0f}, {"compMix", 0.0f, 100.0f, 100.0f}, {"invert", 0.0f, 1.0f, 0.0f},
                {"distance", 0.0f, 100.0f, 0.0f}, {"height", -100.0f, 100.0f, 0.0f}};
            return rows[id < stripParamCount ? id : 0];
        }

        class ChannelStrip
        {
        public:
            void prepare(const double rate)
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_invScale = 44100.0 / m_rate;
                m_values = defaults();
                m_trimTarget = m_trimGain = 1.0f; m_trimRemaining = 0;
                m_spaceAlpha = float(1.0 - std::exp(-double(spaceChunk) / (double(space::smoothSeconds) * m_rate)));
                m_dist = m_height = 0.0f;
                reset();
                designAll();
            }
            // G4: the comp's deepest gain over the last block it ran (1 = none; the parallel Mix counted, the makeup not). A meter, never part of the sound.
            [[nodiscard]] float compMinGain() const { return m_values[stripComp] > 0.0f ? m_compMinGain : 1.0f; }
            // Filter and comp memory back to rest. The settings stay.
            void reset()
            {
                for(Svf* f : {&m_hpf, &m_low, &m_mid, &m_high, &m_air, &m_tilt}) f->ic1 = f->ic2 = 0.0f;   // the memory only: the designed coefficients stay
                m_controlApos = m_controlAneg = m_controlBpos = m_controlBneg = 1.0;
                m_targetpos = m_targetneg = 1.0;
                for(double& v : m_lastAbs) v = 0.0;
                m_flip = false;
            }
            // How many samples back the comp's slow-recovery term reads the output: 1 (the default) is upstream's exact maths; 2 measured 1.6e-3 off it and 4 3.8e-3, for
            // 30 % and 55 % less comp time (the recurrence through the last output is what bounds the loop). The bus Comp insert (fnaMixInserts.h) takes 4 to meet its budget.
            // Set before the first block; any other value reads as 1.
            void setOutputLag(const uint32_t lag) { m_lag = lag == 2 || lag == 4 ? lag : 1; reset(); }
            // An export's defined state: the settings stay, the memory is at rest and the trim stands at its target.
            void clearTails() { m_trimGain = m_trimTarget; m_trimRemaining = 0; m_dist = m_values[stripDistance] * 0.01f; m_height = m_values[stripHeight] * 0.01f; designSpace(); reset(); }
            // All settings back to neutral (a flat strip).
            void clear() { prepare(m_rate); }
            // One value, clamped to its row. False for an unknown id or a non-finite value. `rampFrames` is the trim's gain ramp.
            bool set(const uint32_t id, const float value, const uint32_t rampFrames)
            {
                if(id >= stripParamCount || !std::isfinite(value)) return false;
                const auto& row = stripRow(id);
                float v = std::clamp(value, row.min, row.max);
                if(id == stripHpf && v > 0.0f && v < 20.0f) v = 20.0f;   // 0 is off, the rest starts at 20 Hz
                m_values[id] = v;
                switch(id)
                {
                case stripTrim: case stripInvert:
                {
                    const float mag = m_values[stripTrim] == 0.0f ? 1.0f : std::pow(10.0f, m_values[stripTrim] * 0.05f);
                    m_trimTarget = m_values[stripInvert] >= 0.5f ? -mag : mag;
                    if(rampFrames > 1 && m_trimTarget != m_trimGain) { m_trimRemaining = rampFrames; m_trimStep = (m_trimTarget - m_trimGain) / float(rampFrames); }
                    else { m_trimGain = m_trimTarget; m_trimRemaining = 0; }
                    break;
                }
                case stripHpf: designHpf(); break;
                case stripLow: designLow(); break;
                case stripMid: case stripMidFreq: designMid(); break;
                case stripHigh: designHigh(); break;
                case stripDistance: case stripHeight: break;   // the glide moves toward the new target inside process()
                default: designComp(); break;
                }
                return true;
            }
            [[nodiscard]] float value(const uint32_t id) const { return id < stripParamCount ? m_values[id] : 0.0f; }
            // The track strip's comp runs at the voiced level through the one alignment (gain fix 4); off for the Comp insert kind, which the registry aligns.
            void setCompAligned(const bool on) { m_compAligned = on; }
            [[nodiscard]] bool compAligned() const { return m_compAligned; }
            [[nodiscard]] double rate() const { return m_rate; }   // the rate prepare() was given (the graph rate; the response picture measures at it)
            // Nothing to do: every section at its neutral value.
            [[nodiscard]] bool flat() const
            {
                return m_trimGain == 1.0f && m_trimRemaining == 0 && m_values[stripHpf] == 0.0f && m_values[stripLow] == 0.0f &&
                       m_values[stripMid] == 0.0f && m_values[stripHigh] == 0.0f && m_values[stripComp] == 0.0f && !spaceOn();
            }
            // Spatial depth has something to do: a distance or height set, or the glide still on its way back to 0.
            [[nodiscard]] bool spaceOn() const { return m_values[stripDistance] != 0.0f || m_values[stripHeight] != 0.0f || m_dist != 0.0f || m_height != 0.0f; }
            [[nodiscard]] float spaceDistance() const { return m_dist; }   // the glide's current distance 0..1 (tests, pictures)
            // In place, n samples (mono). A flat strip returns before touching a sample.
            void process(float* x, const uint32_t n)
            {
                if(flat()) return;
                if(m_trimRemaining || m_trimGain != 1.0f)
                {
                    for(uint32_t i = 0; i < n; ++i)
                    {
                        if(m_trimRemaining) { m_trimGain += m_trimStep; if(--m_trimRemaining == 0) m_trimGain = m_trimTarget; }
                        x[i] *= m_trimGain;
                    }
                }
                const unsigned mask = (m_values[stripHpf] > 0.0f ? 1u : 0u) | (m_values[stripLow] != 0.0f ? 2u : 0u) | (m_values[stripMid] != 0.0f ? 4u : 0u) |
                                      (m_values[stripHigh] != 0.0f ? 8u : 0u);
                switch(mask)   // one pass over the block with exactly the sections that are on: the filters' recurrences overlap instead of running one after the other
                {
                case 1: filters<true, false, false, false>(x, n); break;
                case 2: filters<false, true, false, false>(x, n); break;
                case 3: filters<true, true, false, false>(x, n); break;
                case 4: filters<false, false, true, false>(x, n); break;
                case 5: filters<true, false, true, false>(x, n); break;
                case 6: filters<false, true, true, false>(x, n); break;
                case 7: filters<true, true, true, false>(x, n); break;
                case 8: filters<false, false, false, true>(x, n); break;
                case 9: filters<true, false, false, true>(x, n); break;
                case 10: filters<false, true, false, true>(x, n); break;
                case 11: filters<true, true, false, true>(x, n); break;
                case 12: filters<false, false, true, true>(x, n); break;
                case 13: filters<true, false, true, true>(x, n); break;
                case 14: filters<false, true, true, true>(x, n); break;
                case 15: filters<true, true, true, true>(x, n); break;
                default: break;
                }
                if(m_values[stripComp] > 0.0f)
                {   // gain staging (fix 4): ButterComp2 was voiced with tracks near -10 dBFS. The track strip (compAligned) runs it insertAlignDb louder and hands the
                    // signal back the same amount quieter (the one LevelAligned mechanism, fnaInternalLevel.h), so at the internal level it compresses as it was voiced
                    // to, net gain 0 dB. The Comp insert kind (InsertComp) leaves this off: the registry wraps it in LevelAligned itself. The strip runs at the mix level
                    // (wordToMix over the word scale the alignment was voiced from), so the pair carries mixToWord / wordToMix: the same operating point to the bit.
                    if(m_compAligned) for(uint32_t i = 0; i < n; ++i) x[i] *= compAlignUp;
                    if(m_lag == 4) compress<4>(x, n); else if(m_lag == 2) compress<2>(x, n); else compress<1>(x, n);
                    if(m_compAligned) for(uint32_t i = 0; i < n; ++i) x[i] *= compAlignDown;
                }
                if(spaceOn()) spatial(x, n);
                flush();
            }

        private:
            struct Svf { float ic1 = 0.0f, ic2 = 0.0f; float g = 0.0f, a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, k = 1.0f; };

            static constexpr float qButterworth = 0.70710678f;
            static constexpr float compAlignUp = mix::insertAlignGain * mix::mixToWord, compAlignDown = mix::insertAlignInverse * mix::wordToMix;

            [[nodiscard]] static std::array<float, stripParamCount> defaults()
            {
                std::array<float, stripParamCount> v{};
                for(uint32_t i = 0; i < stripParamCount; ++i) v[i] = stripRow(i).neutral;
                return v;
            }
            void setSvf(Svf& f, const double g, const double k) const
            {
                f.g = float(g); f.k = float(k);
                const double a1 = 1.0 / (1.0 + g * (g + k));
                f.a1 = float(a1); f.a2 = float(g * a1); f.a3 = float(g * g * a1);
            }
            [[nodiscard]] double prewarp(const double hz) const
            {
                const double f = std::min(hz, m_rate * 0.45);
                return std::tan(3.14159265358979323846 * f / m_rate);
            }
            void designHpf() { setSvf(m_hpf, prewarp(std::max(20.0f, m_values[stripHpf])), 1.0 / qButterworth); }
            // Low shelf (Simper): g = tan / sqrt(A); mix m0 = 1, m1 = k (A - 1), m2 = A^2 - 1 over input, band, low.
            void designLow()
            {
                const double A = std::pow(10.0, double(m_values[stripLow]) / 40.0), k = 1.0 / qButterworth;
                setSvf(m_low, prewarp(100.0) / std::sqrt(A), k);
                m_lowM0 = 1.0f; m_lowM1 = float(k * (A - 1.0)); m_lowM2 = float(A * A - 1.0);
            }
            // High shelf: g = tan sqrt(A); m0 = A^2, m1 = k (1 - A) A, m2 = 1 - A^2.
            void designHigh()
            {
                const double A = std::pow(10.0, double(m_values[stripHigh]) / 40.0), k = 1.0 / qButterworth;
                setSvf(m_high, prewarp(8000.0) * std::sqrt(A), k);
                m_highM0 = float(A * A); m_highM1 = float(k * (1.0 - A) * A); m_highM2 = float(1.0 - A * A);
            }
            // Bell, Q 0.9: k = 1 / (Q A); out = in + k (A^2 - 1) band.
            void designMid()
            {
                const double A = std::pow(10.0, double(m_values[stripMid]) / 40.0), k = 1.0 / (0.9 * A);
                setSvf(m_mid, prewarp(m_values[stripMidFreq]), k);
                m_midM1 = float(k * (A * A - 1.0));
            }
            void designComp()
            {
                const double a = double(m_values[stripComp]) / 100.0;   // upstream knob A
                m_inputgain = std::pow(10.0, (a * 14.0) / 20.0);
                m_compfactor = 0.012 * (a / 135.0);
                m_outputgain = (m_inputgain - 1.0) / 1.5 + 1.0;
                m_wet = double(m_values[stripCompMix]) / 100.0;
            }
            void designAll() { designHpf(); designLow(); designMid(); designHigh(); designComp(); designSpace(); }

            // Spatial depth: the air low-pass (Butterworth, the cutoff falls with distance) and the height shelf, for the glide's current values.
            void designSpace()
            {
                const double hz = double(space::airNearHz) * std::pow(double(space::airFarHz) / double(space::airNearHz), double(m_dist));
                setSvf(m_air, prewarp(hz), 1.0 / qButterworth);
                m_airWet = std::min(1.0f, m_dist / space::fadeIn);
                const double A = std::pow(10.0, double(m_height * space::heightDb) / 40.0), k = 1.0 / qButterworth;
                setSvf(m_tilt, prewarp(space::heightHz) * std::sqrt(A), k);
                m_tiltM0 = float(A * A); m_tiltM1 = float(k * (1.0 - A) * A); m_tiltM2 = float(1.0 - A * A);
            }
            // In chunks of spaceChunk frames: the glide moves one step per chunk (a one-pole at smoothSeconds) and the filters are redesigned only while it moves.
            void spatial(float* x, const uint32_t n)
            {
                const float dT = m_values[stripDistance] * 0.01f, hT = m_values[stripHeight] * 0.01f;
                for(uint32_t at = 0; at < n; at += spaceChunk)
                {
                    const uint32_t len = std::min(spaceChunk, n - at);
                    float* p = x + at;
                    // The air filter runs whenever spatial depth is on, so its memory follows the signal before its wet share (0 at distance 0) grows:
                    // leaving distance 0 is a glide, never a filter starting from rest. The glide steps after the chunk.
                    if(m_dist > 0.0f || dT > 0.0f)
                    {
                        Svf f = m_air; const float w = m_airWet;
                        for(uint32_t i = 0; i < len; ++i) { const float v = p[i]; p[i] = v + w * (lowPass(f, v) - v); }
                        m_air = f;
                    }
                    else m_air.ic1 = m_air.ic2 = 0.0f;
                    if(m_height != 0.0f)
                    {
                        Svf f = m_tilt;
                        for(uint32_t i = 0; i < len; ++i) p[i] = shelf(f, p[i], m_tiltM0, m_tiltM1, m_tiltM2);
                        m_tilt = f;
                    }
                    else m_tilt.ic1 = m_tilt.ic2 = 0.0f;
                    if(m_dist != dT || m_height != hT)
                    {
                        m_dist += (dT - m_dist) * m_spaceAlpha; if(std::fabs(dT - m_dist) < 1e-5f) m_dist = dT;
                        m_height += (hT - m_height) * m_spaceAlpha; if(std::fabs(hT - m_height) < 1e-5f) m_height = hT;
                        designSpace();
                    }
                }
            }
            static float lowPass(Svf& f, const float x)
            {
                const float v3 = x - f.ic2;
                const float v1 = f.a1 * f.ic1 + f.a2 * v3;
                const float v2 = f.ic2 + f.a2 * f.ic1 + f.a3 * v3;
                f.ic1 = 2.0f * v1 - f.ic1;
                f.ic2 = 2.0f * v2 - f.ic2;
                return v2;
            }

            // The state lives in locals for the pass (the output pointer could alias a member as far as the compiler knows).
            template<bool H, bool L, bool M, bool Hi> void filters(float* x, const uint32_t n)
            {
                Svf h = m_hpf, l = m_low, m = m_mid, hi = m_high;
                const float l0 = m_lowM0, l1 = m_lowM1, l2 = m_lowM2, m1 = m_midM1, h0 = m_highM0, h1 = m_highM1, h2 = m_highM2;
                for(uint32_t i = 0; i < n; ++i)
                {
                    float v = x[i];
                    if(H) v = highPass(h, v);
                    if(L) v = shelf(l, v, l0, l1, l2);
                    if(M) v = bell(m, v, m1);
                    if(Hi) v = shelf(hi, v, h0, h1, h2);
                    x[i] = v;
                }
                m_hpf = h; m_low = l; m_mid = m; m_high = hi;
            }

            static float highPass(Svf& f, const float x)
            {
                const float v3 = x - f.ic2;
                const float v1 = f.a1 * f.ic1 + f.a2 * v3;
                const float v2 = f.ic2 + f.a2 * f.ic1 + f.a3 * v3;
                f.ic1 = 2.0f * v1 - f.ic1;
                f.ic2 = 2.0f * v2 - f.ic2;
                return x - f.k * v1 - v2;
            }
            static float shelf(Svf& f, const float x, const float m0, const float m1, const float m2)
            {
                const float v3 = x - f.ic2;
                const float v1 = f.a1 * f.ic1 + f.a2 * v3;
                const float v2 = f.ic2 + f.a2 * f.ic1 + f.a3 * v3;
                f.ic1 = 2.0f * v1 - f.ic1;
                f.ic2 = 2.0f * v2 - f.ic2;
                return m0 * x + m1 * v1 + m2 * v2;
            }
            static float bell(Svf& f, const float x, const float m1)
            {
                const float v3 = x - f.ic2;
                const float v1 = f.a1 * f.ic1 + f.a2 * v3;
                const float v2 = f.ic2 + f.a2 * f.ic1 + f.a3 * v3;
                f.ic1 = 2.0f * v1 - f.ic1;
                f.ic2 = 2.0f * v2 - f.ic2;
                return x + m1 * v1;
            }

            // ButterComp2, one channel: upstream's processDoubleReplacing without the dither and the noise source. Port changes for speed (the recurrence through the
            // last output, a divide, the target and a second divide, is what bounds the loop): 1/outputgain and 1/overallscale are multiplications, the state is in locals for
            // the pass, and the "slow recovery while the output is high" term can read the output `outputLag` samples back (1 = upstream's exact maths).
            template<uint32_t lag> void compress(float* x, const uint32_t n)
            {
                double controlApos = m_controlApos, controlAneg = m_controlAneg, controlBpos = m_controlBpos, controlBneg = m_controlBneg;
                double targetpos = m_targetpos, targetneg = m_targetneg, lastAbs[4] = {m_lastAbs[0], m_lastAbs[1], m_lastAbs[2], m_lastAbs[3]};
                bool flip = m_flip;
                const double inputgain = m_inputgain, factor = m_compfactor * m_invScale, invOut = 1.0 / m_outputgain, wet = m_wet, dryAmount = 1.0 - m_wet;
                const bool blend = wet != 1.0;
                double minTotal = 1.0;   // G4 meter only: the deepest gain of the block (1 = none), the makeup left out
                for(uint32_t i = 0; i < n; ++i)
                {
                    const double dry = double(x[i]);
                    double in = dry * inputgain;
                    double divisor = factor / (1.0 + lastAbs[i & (lag - 1)]);
                    const double remainder = divisor;
                    divisor = 1.0 - divisor;

                    double inputpos = in + 1.0;
                    if(inputpos < 0.0) inputpos = 0.0;
                    double outputpos = inputpos * 0.5;
                    if(outputpos > 1.0) outputpos = 1.0;
                    inputpos *= inputpos;
                    targetpos = targetpos * divisor + inputpos * remainder;

                    double inputneg = (-in) + 1.0;
                    if(inputneg < 0.0) inputneg = 0.0;
                    double outputneg = inputneg * 0.5;
                    if(outputneg > 1.0) outputneg = 1.0;
                    inputneg *= inputneg;
                    targetneg = targetneg * divisor + inputneg * remainder;

                    // Only the side the sample is on needs its control updated (the other calc is unused upstream too).
                    if(in > 0.0)
                    {
                        const double inv = 1.0 / targetpos, calc = inv * inv;
                        double& control = flip ? controlApos : controlBpos;
                        control = control * divisor + calc * remainder;
                    }
                    else
                    {
                        const double inv = 1.0 / targetneg, calc = inv * inv;
                        double& control = flip ? controlAneg : controlBneg;
                        control = control * divisor + calc * remainder;
                    }
                    const double total = flip ? (controlApos * outputpos + controlAneg * outputneg) : (controlBpos * outputpos + controlBneg * outputneg);
                    if(total < minTotal) minTotal = total;
                    in = in * total * invOut;
                    if(blend) in = in * wet + dry * dryAmount;
                    lastAbs[i & (lag - 1)] = std::fabs(in);
                    flip = !flip;
                    x[i] = float(in);
                }
                // The slot index follows the sample count modulo 4: rotate so the next block continues where this one stopped.
                if(lag > 1 && (n & (lag - 1))) { double t[4]; for(uint32_t k = 0; k < lag; ++k) t[k] = lastAbs[(k + n) & (lag - 1)]; for(uint32_t k = 0; k < lag; ++k) lastAbs[k] = t[k]; }
                m_controlApos = controlApos; m_controlAneg = controlAneg; m_controlBpos = controlBpos; m_controlBneg = controlBneg;
                m_targetpos = targetpos; m_targetneg = targetneg; m_flip = flip;
                for(uint32_t k = 0; k < 4; ++k) m_lastAbs[k] = lastAbs[k];
                m_compMinGain = float(blend ? minTotal * wet + dryAmount : minTotal);
            }

            // Small filter states decay toward zero but never reach denormals (per call, not per sample).
            void flush()
            {
                for(Svf* f : {&m_hpf, &m_low, &m_mid, &m_high, &m_air, &m_tilt})
                {
                    if(std::fabs(f->ic1) < 1e-20f) f->ic1 = 0.0f;
                    if(std::fabs(f->ic2) < 1e-20f) f->ic2 = 0.0f;
                }
                for(double& v : m_lastAbs) if(v < 1e-30) v = 0.0;
            }

            uint32_t m_lag = 1;
            double m_rate = 44100.0, m_invScale = 1.0;
            std::array<float, stripParamCount> m_values = defaults();
            float m_trimGain = 1.0f, m_trimTarget = 1.0f, m_trimStep = 0.0f;
            uint32_t m_trimRemaining = 0;
            Svf m_hpf, m_low, m_mid, m_high;
            float m_lowM0 = 1.0f, m_lowM1 = 0.0f, m_lowM2 = 0.0f, m_midM1 = 0.0f, m_highM0 = 1.0f, m_highM1 = 0.0f, m_highM2 = 0.0f;
            double m_inputgain = 1.0, m_compfactor = 0.0, m_outputgain = 1.0, m_wet = 1.0;
            bool m_compAligned = false;
            static constexpr uint32_t spaceChunk = 16;
            Svf m_air, m_tilt;
            float m_dist = 0.0f, m_height = 0.0f, m_spaceAlpha = 1.0f, m_airWet = 0.0f, m_tiltM0 = 1.0f, m_tiltM1 = 0.0f, m_tiltM2 = 0.0f;
            float m_compMinGain = 1.0f;
            double m_controlApos = 1.0, m_controlAneg = 1.0, m_controlBpos = 1.0, m_controlBneg = 1.0, m_targetpos = 1.0, m_targetneg = 1.0, m_lastAbs[4] = {0.0, 0.0, 0.0, 0.0};
            bool m_flip = false;
        };
    }
}
