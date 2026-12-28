#pragma once
// PARTIALS (machine id 114, key partials, docs/machines/partials.md, review docs/machines/partials.review.md): an additive synthesiser. Up to 256 sine partials
// per voice; every "filter" is a curve over the partials' amplitudes, not an audio filter (the idea of the partial-domain synthesisers: a cutoff that is a
// slope over the partial amplitudes and so cannot ring, a resonance that is a peak in that curve, vowels and combs as amplitude shapes). Own work from
// published methods only (additive synthesis; the second-order sine recursion y[n] = 2 r cos(w) y[n-1] - r^2 y[n-2]); no firmware, no table, no third-party code.
//
// Method (chosen by measurement against IFFT overlap-add, docs/machines/partials.review.md "Method"): an oscillator bank on a control grid.
//   * Drift (DRFT, knob 0; the knob that was PTCH: the played note already sets the pitch): slow analogue-style life, all of it on the control side, per control block,
//     nothing per sample. Every partial has its own slow random pitch wander in cents (two cascaded one-pole filters over a fixed-seed xorshift, soft-limited, so the
//     wander is smooth and bounded by construction; higher partials wander more), a gentle level flutter, a per-voice drift that moves all partials together (held chords
//     beat and breathe) and, in the top half of the knob, a faster shimmer of pitch and level (the beating of detuned unison voices). Drift 0 runs none of it and renders
//     exactly what the voice rendered before the knob existed (docs/machines/partials.md "Drift").
//   * Control side, once per control block (64 frames up to 50 kHz, 128 above): every partial's frequency and amplitude in the log2 domain (log2 Hz, log2
//     amplitude), in passes over plain arrays (structure of arrays, branch-free, so the compiler can vectorise them) with polynomial exp2 / log2 / sincos
//     (no libm on the audio path). Partials at or above the top of the band (min(0.47 fs, 20 kHz)) are never rendered; a raised-cosine taper from
//     min(0.42 fs, 18 kHz) fades them out before they get there, so a sweep never clicks a partial in or out. Partials under -100 dB are not rendered.
//   * Audio side: each live partial is a second-order recursion re-seeded at every control block from its exact phase and its amplitude ramps geometrically
//     from the previous block's value to this block's (the recursion's r): no zipper, no per-sample switch, no per-partial per-sample branch. The recursion
//     runs over the live partials in groups of 32 lanes, each lane its own sum (vectorises without reassociation); the WebAssembly build (no SIMD) keeps
//     four partials in registers instead.
// The voice is a free-running source for the Monomachine track chain (fnaMiMmVoice.h): the track's AMP page is the note's amplitude envelope, as for VA-2;
// DCY adds the partials' own decay (high partials faster), restarted by each note.
// Knobs (positional, 14-bit words = 128 * knob; fractional words are fine steps for modulation): PTCH SHAP STR CUT RES FORM COMB DCY. Laws: docs/machines/partials.md.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_MSC_VER)
#define FNA_PARTIALS_NOINLINE __declspec(noinline)
#else
#define FNA_PARTIALS_NOINLINE __attribute__((noinline))
#endif

namespace fna
{
    namespace partials
    {
        constexpr size_t maxPartials = 256;
        constexpr size_t lanes = 32;                 // partials per synthesis group
        constexpr size_t maxControlFrames = 128;
        constexpr size_t shapeCount = 5;             // saw, square, pulse, organ, bell

        // ---- polynomial maths for the control side (no libm on the audio path: on the plain x86-64 / WebAssembly baseline floor and rint are calls) ----
        // Everything below is branch-free arithmetic (no select a compiler might keep as a branch), so the passes over the partials vectorise.
        // floor for |x| < 2^31 by the integer cast.
        inline int floorInt(const float x) { const int i = int(x); return i - int(float(i) > x); }
        // 2^x for x in [-126, 126]: 2^frac by a degree-6 polynomial (relative error under 2e-7), the integer part into the exponent.
        inline float exp2(float x)
        {
            x = std::min(std::max(x, -126.0f), 126.0f);
            const int fl = floorInt(x);
            const float f = x - float(fl);
            const float p = 1.0f + f * (0.693147182f + f * (0.240226507f + f * (0.0555041087f + f * (0.00961812911f + f * (0.00133335581f + f * 0.000154035304f)))));
            uint32_t bits;
            std::memcpy(&bits, &p, sizeof bits);
            bits += uint32_t(fl) << 23;
            float out;
            std::memcpy(&out, &bits, sizeof out);
            return out;
        }
        // log2(x) for x >= 1e-38 (smaller gives about -126): the mantissa folded to [sqrt(1/2), sqrt(2)) and the atanh series to t^9 (absolute error under 1e-7).
        inline float log2(const float xIn)
        {
            const float x = std::max(xIn, 1.0e-38f);
            uint32_t bits;
            std::memcpy(&bits, &x, sizeof bits);
            const int big = int(int32_t(bits & 0x007fffffu) > 0x3504f3);   // mantissa above sqrt(2): fold it down an octave
            const int e = int(bits >> 23) - 127 + big;
            bits = (bits & 0x007fffffu) | (uint32_t(127 - big) << 23);
            float m;
            std::memcpy(&m, &bits, sizeof m);
            const float t = (m - 1.0f) / (m + 1.0f), t2 = t * t;
            return float(e) + 2.88539008f * t * (1.0f + t2 * (0.333333333f + t2 * (0.2f + t2 * (0.142857143f + t2 * 0.111111111f))));
        }
        // sin and cos of 2 pi x, x in turns (|x| < 2^20): one reduction to the nearest quarter turn, |r| <= 1/8, both polynomials (error under 2e-8) and the
        // quadrant's rotation as arithmetic.
        inline void sinCosTurns(const float x, float& s, float& c)
        {
            const int q = floorInt(4.0f * x + 0.5f);
            const float a = 6.28318531f * (x - 0.25f * float(q)), a2 = a * a;
            const float sa = a * (1.0f + a2 * (-0.166666667f + a2 * (0.00833333333f + a2 * (-0.000198412698f + a2 * 2.75573192e-6f))));
            const float ca = 1.0f + a2 * (-0.5f + a2 * (0.0416666667f + a2 * (-0.00138888889f + a2 * (2.48015873e-5f + a2 * -2.75573192e-7f))));
            const float odd = float(q & 1), sSign = 1.0f - float(q & 2), cSign = 1.0f - float((q + 1) & 2);
            s = sSign * (sa + odd * (ca - sa));
            c = cSign * (ca + odd * (sa - ca));
        }
        inline float cosTurns(const float x) { float s, c; sinCosTurns(x, s, c); return c; }

        // ---- the five source spectra (SHAP morphs between neighbours) -------------------------------------------------------------------------------------
        // Partial k (1-based) of shape s: amplitude (before the shape's power normalisation) and frequency ratio against the note. Every shape's ratios rise
        // with k (the control side stops at the first partial above the band) and partial 1 is the note (PTCH is exact on every shape).
        constexpr size_t organBars = 9;
        // Drawbars on the harmonic slots 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1' (harmonics 1 2 3 4 5 6 8) plus 10 and 12 for the top: levels 8 8 6 8 4 6 8 3 3, each step -3 dB.
        constexpr int organHarmonic[organBars] = {1, 2, 3, 4, 5, 6, 8, 10, 12};
        constexpr int organLevel[organBars] = {8, 8, 6, 8, 4, 6, 8, 3, 3};
        // A tuned bell's partials against its strike note (prime 1, tierce 1.2, quint 1.5, nominal 2, ...), then upper partials thinning out; amplitudes in dB.
        constexpr size_t bellPartials = 16;
        constexpr float bellRatio[bellPartials] = {1.0f, 1.2f, 1.5f, 2.0f, 2.5f, 2.66f, 3.0f, 4.0f, 5.33f, 6.0f, 6.8f, 8.0f, 9.4f, 10.9f, 12.6f, 14.5f};
        constexpr float bellDb[bellPartials] = {-4.0f, -6.0f, -12.0f, 0.0f, -10.0f, -14.0f, -12.0f, -9.0f, -16.0f, -14.0f, -18.0f, -20.0f, -24.0f, -26.0f, -30.0f, -34.0f};

        // The vowels of FORM in the knob's order U O A E I (first three formants: frequency Hz, level dB, bandwidth Hz; rounded adult averages from the
        // phonetics literature, widened so a high note's sparse partials still land in them).
        constexpr size_t vowelCount = 5;
        constexpr float vowelHz[vowelCount][3] = {{350.0f, 640.0f, 2400.0f}, {420.0f, 820.0f, 2500.0f}, {700.0f, 1150.0f, 2600.0f}, {420.0f, 1900.0f, 2600.0f}, {280.0f, 2200.0f, 3000.0f}};
        constexpr float vowelDb[vowelCount][3] = {{0.0f, -14.0f, -28.0f}, {0.0f, -8.0f, -22.0f}, {0.0f, -5.0f, -14.0f}, {0.0f, -8.0f, -12.0f}, {0.0f, -14.0f, -10.0f}};
        constexpr float vowelBw[vowelCount][3] = {{90.0f, 110.0f, 200.0f}, {100.0f, 120.0f, 200.0f}, {120.0f, 140.0f, 220.0f}, {100.0f, 150.0f, 220.0f}, {90.0f, 170.0f, 240.0f}};
    }

    class PartialsCandidate
    {
    public:
        static constexpr size_t parameterCount = 8;
        static constexpr size_t maxWord = 16383;
        static constexpr size_t maxPartials = partials::maxPartials;
        static constexpr size_t chainFrames = 16;                 // the Monomachine chain source interface (fnaMiMmVoice.h)
        static constexpr size_t blockLength = 32;

        // The laws (docs/machines/partials.md), one place. Knob = word / 128 (fractional between steps).
        static constexpr double baseHz = 261.6255653005986;     // PTCH 64 = C4; one knob step = one semitone
        static constexpr double cutLowHz = 20.0;                 // CUT 0; CUT 127 opens the slope completely
        static constexpr double cutOctaves = 10.0;               // CUT: 20 Hz .. 20.5 kHz, exponential
        static constexpr double cutSlopeDb = 48.0;               // dB per octave above the cutoff
        static constexpr double cutKneeOctaves = 0.15;           // the hyperbolic knee of the slope (-0.6 dB at the cutoff)
        static constexpr double resMaxDb = 20.0;                 // RES 127: the peak at the cutoff
        static constexpr double resWidthOctaves = 1.0 / 6.0;     // the peak's half width (a Lorentzian over log2 frequency)
        static constexpr double stretchMax = 0.5;                // STR 0 / 127: partial k at k^(1 -+ 0.5)
        static constexpr double combLowHz = 40.0;                // COMB: the first notch, 40 Hz .. 5.1 kHz
        static constexpr double combOctaves = 7.0;
        static constexpr double formFloor = 0.04;                // FORM: the level between formants (-28 dB)
        static constexpr double formMakeupMax = 1.0;             // FORM: +6 dB at a full vowel (only the partials near the formants stay)
        static constexpr double decaySlowSeconds = 8.0;          // DCY 1: time to -60 dB of a 1 kHz partial
        static constexpr double decayFastSeconds = 0.03;         // DCY 127
        static constexpr double floorLog2 = -16.61;              // -100 dB: a partial under it is not rendered
        static constexpr double bandTopHz = 20000.0, bandTaperHz = 18000.0;
        // DRFT (docs/machines/partials.md "Drift"): the bounds at DRFT 127, in cents for partial n (1-based): wander 4.5 + 1.6 log2(n + 1), the voice's own drift 6, the shimmer
        // (DRFT above 64, growing to full at 127) 1.5 + 0.8 log2(n + 1); the sum is about 14.5 cents on partial 1 and 31 on partial 256. The level flutter is at most
        // +-0.35 log2 (+-2.1 dB) and the shimmer's +-0.2 log2 (+-1.2 dB). Each term is the knob times a soft-limited unit process, so the sum can never pass the bound.
        static constexpr double driftWanderBase = 4.5, driftWanderPerOctave = 1.6, driftVoiceCents = 6.0, driftShimmerBase = 1.5, driftShimmerPerOctave = 0.8;
        static constexpr double driftFlutterLog2 = 0.35, driftShimmerLog2 = 0.2;
        static constexpr double driftWanderHz = 0.3, driftVoiceHz = 0.12, driftFlutterHz = 0.7, driftShimmerHz = 2.5;   // the processes' bandwidths
        static double driftCentsBound(const size_t partial)   // partial: 0-based index
        {
            const double l = std::log2(double(partial) + 2.0);
            return driftWanderBase + driftWanderPerOctave * l + driftVoiceCents + driftShimmerBase + driftShimmerPerOctave * l;
        }
        // The output calibration (word scale: the default hit peaks around -24 dBFS through the Monomachine chain, fnaMachineKitTest partials).
        static constexpr float kOutputLevel = 0.315f;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto word : raw.words) if(word > maxWord) return false; return true; }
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
        // DRFT SHAP STR CUT RES FORM COMB DCY: no drift, a saw, harmonic, the slope at 3.7 kHz with a little peak, no vowel, no comb, a gentle high-partial decay. The pitch is the played note (C4 at note 60).
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {0, 0, 64, 96, 24, 0, 0, 40}; }
        static Raw defaultControls() { Raw raw; fromKnobs(defaultKnobs(), raw); return raw; }
        static constexpr const char* shapeNames[partials::shapeCount] = {"Saw", "Square", "Pulse", "Organ", "Bell"};
        static constexpr const char* vowelNames[partials::vowelCount] = {"U", "O", "A", "E", "I"};

        // The decoded knobs (control side; also the test's and the laws tool's single source).
        struct Plan
        {
            double hz = baseHz;          // the note (partial 1)
            double drift = 0.0;          // DRFT 0..1 (0 = off: no drift code runs)
            int shape = 0;               // the lower of the two shapes SHAP blends
            double shapeMix = 0.0;       // 0 = shape, 1 = shape + 1
            double stretch = 0.0;        // partial k at ratio_k^(1 + stretch)
            double cutHz = 0.0;          // 0 = open (CUT 127)
            double resDb = 0.0;
            double formAmount = 0.0;     // 0 = off; the vowel blend below
            int vowel = 0;
            double vowelMix = 0.0;
            double combAmount = 0.0;     // notch depth 0..0.995
            double combHz = combLowHz;   // the first notch (notches at 1, 3, 5, ... times it)
            double decaySeconds = 0.0;   // 0 = off; else time to -60 dB of a 1 kHz partial
        };
        // SHAP: the pure spectra at 0 (saw), 32 (square), 64 (pulse), 96 (organ) and 127 (bell), blended linearly between neighbours.
        static double shapeOf(const double k) { const double c = std::clamp(k, 0.0, 127.0); return c <= 96.0 ? c / 32.0 : 3.0 + (c - 96.0) / 31.0; }
        static double cutoffOf(const double k) { return cutLowHz * std::exp2(cutOctaves * std::clamp(k, 0.0, 127.0) / 127.0); }
        static double stretchOf(const double k) { const double x = std::clamp((k - 64.0) / 63.0, -1.0, 1.0); return stretchMax * x * std::fabs(x); }
        static double decayOf(const double k) { return k < 0.5 ? 0.0 : decaySlowSeconds * std::pow(decayFastSeconds / decaySlowSeconds, std::clamp((k - 1.0) / 126.0, 0.0, 1.0)); }
        static double combOf(const double k) { return combLowHz * std::exp2(combOctaves * std::clamp((k - 8.0) / 119.0, 0.0, 1.0)); }
        static Plan decode(const Raw& raw, const double pitchRatio, const double sampleRate)
        {
            const auto k = [&raw](const size_t i) { return double(raw.words[i]) / 128.0; };
            Plan p;
            p.hz = std::clamp(baseHz * pitchRatio, 8.0, 0.45 * sampleRate);
            p.drift = std::clamp(k(0) / 127.0, 0.0, 1.0);
            const double s = shapeOf(k(1));
            p.shape = std::min(int(s), int(partials::shapeCount) - 2);
            p.shapeMix = s - double(p.shape);
            p.stretch = stretchOf(k(2));
            p.cutHz = k(3) >= 126.5 ? 0.0 : cutoffOf(k(3));
            p.resDb = resMaxDb * std::clamp(k(4), 0.0, 127.0) / 127.0;
            p.formAmount = std::clamp(k(5) / 12.0, 0.0, 1.0);
            const double v = std::clamp((k(5) - 12.0) / 115.0, 0.0, 1.0) * double(partials::vowelCount - 1);
            p.vowel = std::min(int(v), int(partials::vowelCount) - 2);
            p.vowelMix = v - double(p.vowel);
            p.combAmount = 0.995 * std::clamp(k(6) / 8.0, 0.0, 1.0);
            p.combHz = combOf(k(6));
            p.decaySeconds = decayOf(k(7));
            return p;
        }

        PartialsCandidate() = default;
        PartialsCandidate(const PartialsCandidate&) = delete;
        PartialsCandidate& operator=(const PartialsCandidate&) = delete;

        // No allocation, no lock: the tables are this voice's own arrays (prepare may run on the audio thread at a voice's first note).
        bool prepare(const double sampleRate)
        {
            if(!(sampleRate >= 8000.0) || sampleRate > 192000.0) return false;
            m_rate = sampleRate;
            m_rateF = float(sampleRate);
            m_control = sampleRate <= 50000.0 ? 64 : 128;
            m_bandTop = float(std::min(0.47 * sampleRate, bandTopHz));
            m_bandTaper = float(std::min(0.42 * sampleRate, bandTaperHz));
            buildShapes();
            buildDrift();
            m_controls = defaultControls();
            m_pitchRatio = 1.0;
            m_prepared = true;
            init();
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // Machine change: every partial silent at phase 0, the decay restarted; the controls stay.
        void init()
        {
            std::fill(std::begin(m_phase), std::end(m_phase), 0.0f);
            std::fill(std::begin(m_ampLog), std::end(m_ampLog), silentLog);
            std::fill(std::begin(m_decayLog), std::end(m_decayLog), 0.0f);
            std::fill(std::begin(m_targetLog), std::end(m_targetLog), silentLog);
            std::fill(std::begin(m_hz), std::end(m_hz), 0.0f);
            m_band = 0;
            seedDrift();
            m_pos = m_control;   // the next read computes a block
            m_velocity = 1.0f;
            m_pending = false;
            m_live = 0;
        }

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            m_pitchRatio = pitchRatio;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the partials keep running (free phases, no click); their decay (DCY) restarts at the next control block, the velocity scales the level.
        void trigger(const float velocity)
        {
            if(!m_prepared) return;
            m_velocity = std::clamp(velocity, 0.0f, 1.0f);
            m_pending = true;
        }
        void release() {}
        // The drift's fixed-seed generator: a voice that starts fresh gets its own seed from the engine (a counter of the voices started), so the notes of a chord drift
        // differently; the same seed gives the same drift. Takes effect at init().
        void setDriftSeed(const uint32_t seed) { m_driftSeed = seed; }

        // The Monomachine chain source: 16 frames at the internal level.
        bool renderChainBlock(float* out16)
        {
            if(!m_prepared) { std::fill(out16, out16 + chainFrames, 0.0f); return false; }
            render(out16, chainFrames);
            return true;
        }
        // A plain block for the tests (32 frames).
        using Block = std::array<float, blockLength>;
        bool processBlock(Block& out)
        {
            if(!m_prepared) { out.fill(0.0f); return false; }
            render(out.data(), blockLength);
            return true;
        }
        void render(float* out, size_t frames)
        {
            while(frames != 0)
            {
                if(m_pos >= m_control) controlBlock();
                const size_t n = std::min(frames, m_control - m_pos);
                std::memcpy(out, m_buffer + m_pos, n * sizeof(float));
                out += n; frames -= n; m_pos += n;
            }
        }
        [[nodiscard]] bool sounding() const { return m_live != 0; }
        [[nodiscard]] double sampleRate() const { return m_rate; }
        [[nodiscard]] size_t controlFrames() const { return m_control; }
        [[nodiscard]] size_t livePartials() const { return m_live; }
        // The test's view of the partial domain after the last control block: partial i's frequency in Hz (0 = off the band) and its amplitude (linear,
        // before the output level and the velocity; 0 = not rendered).
        [[nodiscard]] float partialHz(const size_t i) const { return i < m_band ? m_hz[i] : 0.0f; }
        [[nodiscard]] float partialAmplitude(const size_t i) const { return i < m_band && m_targetLog[i] > silentLog ? partials::exp2(m_targetLog[i] - m_levelLog) : 0.0f; }

    private:
        static constexpr float silentLog = -127.0f;            // a partial that is not sounding

        // Per-shape tables (built once in prepare): linear amplitude after the shape's power normalisation (the first 64 partials carry unit power) and
        // log2 frequency ratio. SHAP blends the amplitudes linearly (a partial one shape lacks fades in proportion) and the ratios in log2 (a glide).
        void buildShapes()
        {
            using namespace partials;
            constexpr double pi = 3.14159265358979323846;
            for(size_t s = 0; s < shapeCount; ++s)
            {
                double power = 0.0;
                for(size_t i = 0; i < maxPartials; ++i)
                {
                    const int k = int(i) + 1;
                    double a = 0.0, ratio = double(k);
                    switch(s)
                    {
                        case 0: a = 1.0 / k; break;                                                                    // saw
                        case 1: a = (k & 1) ? 1.0 / k : 0.0; break;                                                    // square
                        case 2: a = std::fabs(std::sin(pi * k / 8.0)) / (k * std::sin(pi / 8.0)); break;               // 12.5 % pulse
                        case 3:                                                                                         // organ drawbars
                            for(size_t b = 0; b < organBars; ++b) if(organHarmonic[b] == k) a = std::pow(10.0, -3.0 * (8 - organLevel[b]) / 20.0);
                            break;
                        default:                                                                                        // bell
                            if(i < bellPartials) { ratio = bellRatio[i]; a = std::pow(10.0, bellDb[i] / 20.0); }
                            else ratio = double(bellRatio[bellPartials - 1]) * double(k) / double(bellPartials);
                            break;
                    }
                    m_shapeAmp[s][i] = float(a);
                    if(i < 64) power += a * a;
                    m_shapeLogRatio[s][i] = float(std::log2(ratio));
                }
                const double norm = 1.0 / std::sqrt(std::max(power, 1.0e-12));
                for(size_t i = 0; i < maxPartials; ++i) m_shapeAmp[s][i] = float(double(m_shapeAmp[s][i]) * norm);
            }
        }

        // ---- Drift ----------------------------------------------------------------------------------------------------------------------------------
        // A unit process per partial and per kind: white noise (a xorshift32 per partial, three decorrelated draws per step) through two cascaded one-pole filters, then
        // x / (1 + |x|) (smooth, strictly inside +-1). The filters' coefficient is per control block, from the bandwidth in Hz; the gain brings the filtered noise to a
        // standard deviation of 1.5 before the limiter (about +-0.6 most of the time, now and then near +-1).
        static float driftCoefficient(const double hz, const double controlRate) { return float(1.0 - std::exp(-6.283185307179586 * hz / controlRate)); }
        static float driftGain(const float a) { return float(1.5 * std::sqrt(12.0 / double(a))); }   // 2 cascaded poles of a white +-1 noise: sd = sqrt(a / 12)
        static float softLimit(const float x) { return x / (1.0f + std::fabs(x)); }
        static uint32_t xorshift(uint32_t x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

        void buildDrift()
        {
            const double rate = m_rate / double(m_control);
            m_aWander = driftCoefficient(driftWanderHz, rate); m_aVoice = driftCoefficient(driftVoiceHz, rate);
            m_aFlutter = driftCoefficient(driftFlutterHz, rate); m_aShimmer = driftCoefficient(driftShimmerHz, rate);
            m_gWander = driftGain(m_aWander); m_gVoice = driftGain(m_aVoice); m_gFlutter = driftGain(m_aFlutter); m_gShimmer = driftGain(m_aShimmer);
            for(size_t i = 0; i < partials::maxPartials; ++i)
            {
                const double l = std::log2(double(i) + 2.0);
                m_driftWander[i] = float((driftWanderBase + driftWanderPerOctave * l) / 1200.0);
                m_driftShimmer[i] = float((driftShimmerBase + driftShimmerPerOctave * l) / 1200.0);
            }
        }
        // Every drift state at a seeded start (the filters run in from rest, settled over a few seconds, so a voice starts calm and then moves).
        void seedDrift()
        {
            uint32_t r = m_driftSeed * 2654435761u + 0x9e3779b9u;
            for(size_t i = 0; i < partials::maxPartials; ++i)
            {
                r = xorshift(r ? r : 0x1234567u);
                m_rng[i] = r;
                m_w1[i] = m_w2[i] = m_f1[i] = m_f2[i] = m_s1[i] = m_s2[i] = 0.0f;
                m_driftLevel[i] = 0.0f;
            }
            m_v1 = m_v2 = 0.0f;
            m_voiceRng = xorshift(r ^ 0xa5a5a5a5u);
        }
        // One control block of drift for the partials below the band: their log2 and linear frequency moved, the level flutter written to m_driftLevel. Nothing here runs at DRFT 0.
        void drift(const float d, const size_t band)
        {
            const float shimmer = std::min(std::max((d - 0.5f) * 2.0f, 0.0f), 1.0f);
            const float inv31 = 1.0f / 2147483648.0f;
            m_voiceRng = xorshift(m_voiceRng);
            m_v1 += m_aVoice * (float(int32_t(m_voiceRng)) * inv31 - m_v1);
            m_v2 += m_aVoice * (m_v1 - m_v2);
            const float vc = d * float(driftVoiceCents) * softLimit(m_gVoice * m_v2) * (1.0f / 1200.0f);   // octaves, all partials together
            const float flutterScale = d * float(driftFlutterLog2), shimLevel = shimmer * float(driftShimmerLog2);
            const float aW = m_aWander, aF = m_aFlutter, aS = m_aShimmer, gW = m_gWander, gF = m_gFlutter, gS = m_gShimmer, top = m_bandTop;
            for(size_t i = 0; i < band; ++i)
            {
                const uint32_t r = xorshift(m_rng[i]);
                m_rng[i] = r;
                const float u1 = float(int32_t(r)) * inv31, u2 = float(int32_t(r * 2654435761u)) * inv31, u3 = float(int32_t((r ^ (r >> 15)) * 2246822519u)) * inv31;
                m_w1[i] += aW * (u1 - m_w1[i]); m_w2[i] += aW * (m_w1[i] - m_w2[i]);
                m_f1[i] += aF * (u2 - m_f1[i]); m_f2[i] += aF * (m_f1[i] - m_f2[i]);
                m_s1[i] += aS * (u3 - m_s1[i]); m_s2[i] += aS * (m_s1[i] - m_s2[i]);
                const float sh = softLimit(gS * m_s2[i]);
                const float oct = d * m_driftWander[i] * softLimit(gW * m_w2[i]) + vc + shimmer * m_driftShimmer[i] * sh;   // octaves
                m_driftLevel[i] = flutterScale * softLimit(gF * m_f2[i]) + shimLevel * sh;
                m_lf[i] += oct;
                m_hz[i] = std::min(m_hz[i] * partials::exp2(oct), top);
            }
        }

        // One control block: every partial's frequency and target in passes over the arrays, the live ones gathered, seeded and run.
        void controlBlock()
        {
            using namespace partials;
            const size_t C = m_control;
            m_pos = 0;
            const Plan p = decode(m_controls, m_pitchRatio, m_rate);
            if(m_pending) { std::fill(std::begin(m_decayLog), std::end(m_decayLog), 0.0f); m_pending = false; }
            const float invRate = 1.0f / m_rateF;

            // pass 1: frequencies (the harmonic shapes unstretched: partial k at exactly k times the note), and the band: the partials rise with i
            const float log2Hz = float(std::log2(p.hz));
            const float stretch1 = float(1.0 + p.stretch);
            const float mixB = float(p.shapeMix), mixA = 1.0f - mixB;
            const float* ampA = m_shapeAmp[p.shape]; const float* ampB = m_shapeAmp[p.shape + 1];
            const float* lrA = m_shapeLogRatio[p.shape]; const float* lrB = m_shapeLogRatio[p.shape + 1];
            float* const lf = m_lf; float* const hz = m_hz;
            if(p.stretch == 0.0 && p.shape + 1 < int(shapeCount) - 1)
            {
                const float hzF = float(p.hz);
                for(int i = 0; i < int(maxPartials); ++i) { lf[i] = log2Hz + lrA[i]; hz[i] = hzF * float(i + 1); }
            }
            else
                for(size_t i = 0; i < maxPartials; ++i) { lf[i] = log2Hz + stretch1 * (mixA * lrA[i] + mixB * lrB[i]); hz[i] = partials::exp2(lf[i]); }
            size_t band = 0;
            while(band < maxPartials && hz[band] < m_bandTop) ++band;
            if(p.drift > 0.0) drift(float(p.drift), band);

            // pass 2: the linear factors (shape blend, vowel, comb, the taper below the band's top)
            float* const lin = m_lin;
            for(size_t i = 0; i < band; ++i) lin[i] = mixA * ampA[i] + mixB * ampB[i];
            if(p.formAmount > 0.0)
            {
                float fHz[3], fGain[3], fInvBw[3];
                for(size_t j = 0; j < 3; ++j)
                {
                    const double t = p.vowelMix;
                    fHz[j] = float(vowelHz[p.vowel][j] + (vowelHz[p.vowel + 1][j] - vowelHz[p.vowel][j]) * t);
                    fGain[j] = float(std::pow(10.0, (vowelDb[p.vowel][j] + (vowelDb[p.vowel + 1][j] - vowelDb[p.vowel][j]) * t) / 20.0));
                    fInvBw[j] = float(1.0 / (vowelBw[p.vowel][j] + (vowelBw[p.vowel + 1][j] - vowelBw[p.vowel][j]) * t));
                }
                const float amt = float(p.formAmount), keep = (1.0f - amt) * float(1.0 + formMakeupMax * p.formAmount), take = amt * float(1.0 + formMakeupMax * p.formAmount), floorF = float(formFloor);
                for(size_t i = 0; i < band; ++i)
                {
                    const float d0 = (hz[i] - fHz[0]) * fInvBw[0], d1 = (hz[i] - fHz[1]) * fInvBw[1], d2 = (hz[i] - fHz[2]) * fInvBw[2];
                    const float g = floorF + fGain[0] / (1.0f + d0 * d0) + fGain[1] / (1.0f + d1 * d1) + fGain[2] / (1.0f + d2 * d2);
                    lin[i] *= keep + take * g;
                }
            }
            if(p.combAmount > 0.0)
            {
                const float amt = float(p.combAmount), inv = float(0.5 / p.combHz);   // c = 1 where f / (2 F) = 1/2, 3/2, ... (notches at F, 3 F, 5 F, ...)
                for(size_t i = 0; i < band; ++i)
                {
                    const float c = 0.5f - 0.5f * partials::cosTurns(hz[i] * inv);
                    const float c2 = c * c;
                    lin[i] *= 1.0f - amt * c2 * c2;
                }
            }
            {
                const float taper = m_bandTaper, inv = 0.5f / std::max(1.0f, m_bandTop - m_bandTaper);
                for(size_t i = band; i-- > 0 && hz[i] > taper;) lin[i] *= 0.5f + 0.5f * partials::cosTurns((hz[i] - taper) * inv);
            }

            // pass 3: log2 amplitude: the linear factors, the output level, the cutoff slope and its peak, the partials' own decay
            m_levelLog = partials::log2(std::max(kOutputLevel * m_velocity, 1.0e-12f));
            float* const tgt = m_targetLog;
            {
                const float levelLog = m_levelLog;
                for(size_t i = 0; i < band; ++i) tgt[i] = partials::log2(lin[i]) + levelLog;
            }
            if(p.drift > 0.0) for(size_t i = 0; i < band; ++i) tgt[i] += m_driftLevel[i];
            if(p.cutHz > 0.0)
            {
                const float dbToLog2 = float(1.0 / (20.0 * std::log10(2.0)));
                const float slope = 0.5f * float(cutSlopeDb) * dbToLog2, knee2 = float(cutKneeOctaves * cutKneeOctaves);
                const float resLog = float(p.resDb) * dbToLog2, resInvW = float(1.0 / resWidthOctaves), cutLog = float(std::log2(p.cutHz));
                for(size_t i = 0; i < band; ++i)
                {
                    const float x = lf[i] - cutLog, u = x * resInvW;
                    tgt[i] += resLog / (1.0f + u * u) - slope * (x + std::sqrt(x * x + knee2));
                }
            }
            if(p.decaySeconds > 0.0)
            {
                // DCY: the log2 amplitude a partial at f Hz loses per block, (log2(1000) / T60 of 1 kHz) * (f / 1 kHz) * block seconds, f no lower than 50 Hz
                const float perHz = float(std::log2(1000.0) / p.decaySeconds / 1000.0 * double(C) / m_rate);
                float* const dl = m_decayLog;
                for(size_t i = 0; i < band; ++i)
                {
                    tgt[i] += dl[i];
                    dl[i] = std::max(dl[i] - perHz * std::max(hz[i], 50.0f), -40.0f);
                }
            }

            // pass 4 (scalar): gather the partials to render: above -100 dB, or sounding last block (one more block down to -100 dB, then off); a partial
            // that left the band fades at its last frequency, capped at the band's top
            const float floorL = float(floorLog2) + m_levelLog;
            size_t n = 0;
            for(size_t i = 0; i < band; ++i)
            {
                const bool was = m_ampLog[i] > silentLog;
                const bool on = tgt[i] >= floorL;
                if(!on) tgt[i] = silentLog;
                if(!on && !was) continue;
                m_gIndex[n] = uint16_t(i);
                m_gW[n] = hz[i] * invRate;
                m_gTo[n] = on ? tgt[i] : m_ampLog[i] + float(floorLog2);
                m_gFrom[n] = was ? m_ampLog[i] : m_gTo[n] + float(floorLog2);   // a new partial fades in from 100 dB under its level (1.5 ms)
                m_gPhase[n] = m_phase[i];
                ++n;
            }
            for(size_t i = band; i < m_band; ++i)
            {
                if(!(m_ampLog[i] > silentLog)) continue;
                m_gIndex[n] = uint16_t(i);
                m_gW[n] = std::min(m_lastHz[i], m_bandTop) * invRate;
                m_gTo[n] = m_ampLog[i] + float(floorLog2);
                m_gFrom[n] = m_ampLog[i];
                m_gPhase[n] = m_phase[i];
                ++n;
            }
            m_live = n;

            // pass 5: the recursion's seed of each gathered partial: y[t] = a0 r^t sin(2 pi (phase + w t)), r ramps a0 to the target over the block
            const float invC = 1.0f / float(C);
            for(size_t g = 0; g < n; ++g)
            {
                const float w = m_gW[g], a0 = partials::exp2(m_gFrom[g]);
                const float r = partials::exp2((m_gTo[g] - m_gFrom[g]) * invC), ir = 1.0f / r;
                float sp, cp, sw, cw;
                partials::sinCosTurns(m_gPhase[g], sp, cp);
                partials::sinCosTurns(w, sw, cw);
                const float s2w = 2.0f * sw * cw, c2w = 2.0f * cw * cw - 1.0f;
                m_a[g] = 2.0f * r * cw;
                m_b[g] = r * r;
                m_y1[g] = a0 * ir * (sp * cw - cp * sw);                // y[-1]
                m_y2[g] = a0 * ir * ir * (sp * c2w - cp * s2w);         // y[-2]
            }
            // pass 6: the state for the next block: the amplitude each partial reached (silent once faded) and the phase of every partial in the band
            for(size_t g = 0; g < n; ++g)
            {
                const size_t i = m_gIndex[g];
                m_ampLog[i] = (i < band && tgt[i] > silentLog) ? m_gTo[g] : silentLog;
            }
            for(size_t i = band; i < m_band; ++i) m_ampLog[i] = silentLog;
            const float turnsPerBlock = float(C);
            for(size_t i = 0; i < band; ++i)
            {
                float adv = hz[i] * invRate * turnsPerBlock;   // exact in float times a power of two; its whole turns dropped first
                adv -= float(partials::floorInt(adv));
                float ph = m_phase[i] + adv;
                ph -= float(ph >= 1.0f);
                m_phase[i] = ph;
                m_lastHz[i] = hz[i];
            }
            m_band = band;
            synthesise(n, C);
        }

        void synthesise(const size_t n, const size_t C)
        {
            using namespace partials;
            const size_t groups = (n + lanes - 1) / lanes;
            for(size_t i = n; i < groups * lanes; ++i) { m_a[i] = 0.0f; m_b[i] = 0.0f; m_y1[i] = 0.0f; m_y2[i] = 0.0f; }
            if(groups == 0) { std::memset(m_buffer, 0, C * sizeof(float)); return; }
            group(0, C, false);   // the first group writes the lane sums, the others add to them
            for(size_t g = 1; g < groups; ++g) group(g * lanes, C, true);
            for(size_t t = 0; t < C; ++t)
            {
                float s = 0.0f;
                for(size_t j = 0; j < lanes; ++j) s += m_acc[t][j];
                m_buffer[t] = s;
            }
        }
#if defined(__EMSCRIPTEN__) && !defined(__wasm_simd128__)
        // WebAssembly without SIMD: four partials at a time in registers, the frames inner (measured fastest there).
        FNA_PARTIALS_NOINLINE void group(const size_t at, const size_t C, const bool add)
        {
            if(!add) std::memset(m_acc, 0, C * sizeof m_acc[0]);
            for(size_t q = 0; q < partials::lanes; q += 4)
            {
                const size_t k = at + q;
                const float a0 = m_a[k], a1 = m_a[k + 1], a2 = m_a[k + 2], a3 = m_a[k + 3];
                const float b0 = m_b[k], b1 = m_b[k + 1], b2 = m_b[k + 2], b3 = m_b[k + 3];
                float u0 = m_y1[k], u1 = m_y1[k + 1], u2 = m_y1[k + 2], u3 = m_y1[k + 3];
                float v0 = m_y2[k], v1 = m_y2[k + 1], v2 = m_y2[k + 2], v3 = m_y2[k + 3];
                if(b0 == 0.0f && b1 == 0.0f && b2 == 0.0f && b3 == 0.0f) continue;   // the padding after the last partial
                for(size_t t = 0; t < C; ++t)
                {
                    const float w0 = a0 * u0 - b0 * v0, w1 = a1 * u1 - b1 * v1, w2 = a2 * u2 - b2 * v2, w3 = a3 * u3 - b3 * v3;
                    v0 = u0; v1 = u1; v2 = u2; v3 = u3; u0 = w0; u1 = w1; u2 = w2; u3 = w3;
                    float* r = m_acc[t] + q;
                    r[0] += w0; r[1] += w1; r[2] += w2; r[3] += w3;
                }
            }
        }
#else
        // 32 partials over the block: two multiplies and a subtraction per partial and frame, each lane its own sum (vectorises without reassociation).
        FNA_PARTIALS_NOINLINE void group(const size_t at, const size_t C, const bool add)
        {
            using partials::lanes;
            float a[lanes], b[lanes], u[lanes], v[lanes];
            for(size_t j = 0; j < lanes; ++j) { a[j] = m_a[at + j]; b[j] = m_b[at + j]; u[j] = m_y1[at + j]; v[j] = m_y2[at + j]; }
            if(add)
                for(size_t t = 0; t < C; ++t)
                {
                    float* acc = m_acc[t];
                    for(size_t j = 0; j < lanes; ++j) { const float y0 = a[j] * u[j] - b[j] * v[j]; v[j] = u[j]; u[j] = y0; acc[j] += y0; }
                }
            else
                for(size_t t = 0; t < C; ++t)
                {
                    float* acc = m_acc[t];
                    for(size_t j = 0; j < lanes; ++j) { const float y0 = a[j] * u[j] - b[j] * v[j]; v[j] = u[j]; u[j] = y0; acc[j] = y0; }
                }
        }
#endif

        // the drift's state (a fixed-seed generator per partial, the filters of the three processes per partial, the voice's own), constants and the level scratch
        uint32_t m_driftSeed = 1, m_voiceRng = 1;
        uint32_t m_rng[partials::maxPartials] = {};
        float m_w1[partials::maxPartials] = {}, m_w2[partials::maxPartials] = {}, m_f1[partials::maxPartials] = {}, m_f2[partials::maxPartials] = {}, m_s1[partials::maxPartials] = {}, m_s2[partials::maxPartials] = {};
        float m_driftWander[partials::maxPartials] = {}, m_driftShimmer[partials::maxPartials] = {}, m_driftLevel[partials::maxPartials] = {};
        float m_v1 = 0.0f, m_v2 = 0.0f;
        float m_aWander = 0.0f, m_aVoice = 0.0f, m_aFlutter = 0.0f, m_aShimmer = 0.0f, m_gWander = 0.0f, m_gVoice = 0.0f, m_gFlutter = 0.0f, m_gShimmer = 0.0f;
        // the per-voice tables (built in prepare)
        float m_shapeAmp[partials::shapeCount][partials::maxPartials] = {};
        float m_shapeLogRatio[partials::shapeCount][partials::maxPartials] = {};
        // the partials' state
        float m_phase[partials::maxPartials] = {};         // turns at the start of the next control block
        float m_ampLog[partials::maxPartials] = {};        // log2 amplitude reached at the end of the last block (silentLog = not sounding)
        float m_decayLog[partials::maxPartials] = {};      // DCY: log2 amplitude lost since the note
        float m_lastHz[partials::maxPartials] = {};
        // the control block's scratch arrays
        float m_lf[partials::maxPartials] = {}, m_hz[partials::maxPartials] = {}, m_lin[partials::maxPartials] = {}, m_targetLog[partials::maxPartials] = {};
        float m_gW[partials::maxPartials] = {}, m_gFrom[partials::maxPartials] = {}, m_gTo[partials::maxPartials] = {}, m_gPhase[partials::maxPartials] = {};
        uint16_t m_gIndex[partials::maxPartials] = {};
        // the recursion over the gathered partials (padded to whole groups)
        alignas(16) float m_a[partials::maxPartials + partials::lanes] = {};
        alignas(16) float m_b[partials::maxPartials + partials::lanes] = {};
        alignas(16) float m_y1[partials::maxPartials + partials::lanes] = {};
        alignas(16) float m_y2[partials::maxPartials + partials::lanes] = {};
        alignas(16) float m_acc[partials::maxControlFrames][partials::lanes] = {};
        float m_buffer[partials::maxControlFrames] = {};
        Raw m_controls = defaultControls();
        double m_rate = 44100.0;
        float m_rateF = 44100.0f;
        double m_pitchRatio = 1.0;
        float m_bandTop = 20000.0f, m_bandTaper = 18000.0f;
        float m_velocity = 1.0f, m_levelLog = 0.0f;
        size_t m_control = 64, m_pos = 64, m_live = 0, m_band = 0;
        bool m_pending = false;
        bool m_prepared = false;
    };
}
