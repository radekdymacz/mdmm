#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxResonator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-S2 (second snare) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-S2 (second snare) machine review): integer words of 24 bits,
    // 56-bit accumulators in int64, a limiter wherever an accumulator is moved into a word. Per 32-sample block, forever (also while
    // silent), after the first block of a note the voice renders
    //   two sine oscillators (TUNE cross-fade) whose frequency words sweep (PTCH, POWR) with a 48-bit phase,
    //   96 words of Fibonacci noise, from which a "dust" generator (decaying kicks where the noise exceeds NTYP) and a white
    //   component (NTYP) are made,
    //   two cascaded resonant second-difference high-pass sections and an all-pole pair (NTUN) that colour the noise,
    //   an envelope of the noise (NOIS rise, NDEC fall) and an exponential gain of the oscillators (DEC).
    // The first block of a note (the "burst" block) is different: a charge ramp (POWR) instead of the oscillators and no noise path.
    //
    // The sine table (32768 words) and the pitch-indexed resonator words are supplied through Tables.
    //
    // Quirks kept on purpose (bit-exact mode): the burst block adds the filtered-noise block left in the scratch buffer by the previous
    // render (the tail), which the state carries; the original CPU upload overwrites the two sweep-decay words with zero (see
    // docs/DSP-MD.md (TRX-S2 (second snare) machine review), not reproduced: the init constants are used).
    class TrxS2Candidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t parameterCount = 8;      // PTCH DEC NOIS NDEC POWR TUNE NTUN NTYP
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        struct Tables
        {
            const int32_t* sine = nullptr;
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return sine && pitch.valid(); }
        };

        // The control words the CPU writer produces (y1..y14 and the constants y10, y11, y12, y13 of the record), signed 24-bit.
        struct Raw
        {
            int32_t pidx = 0;          // y1  pitch index of the first resonator (NTUN)
            int32_t bodyDecay = 0;     // y2  per-sample gain factor once the decay switch has passed (DEC)
            int32_t ampA = 0;          // y3  oscillator 1 level (TUNE)
            int32_t ampB = 0;          // y4  oscillator 2 level (TUNE)
            int32_t decaySwitch = 0;   // y5  blocks before the body gain uses bodyDecay (DEC)
            int32_t charge = 0;        // y6  burst charge level (POWR)
            int32_t step1 = 0;         // y7  oscillator 1 frequency word (PTCH)
            int32_t step2 = 0;         // y8  oscillator 2 frequency word (PTCH)
            int32_t whiteLevel = 0;    // y9  white-noise level mixed into the dust (NTYP)
            int32_t ramp1 = 0;         // ya  oscillator 1 sweep increment (POWR)
            int32_t ramp2 = 0;         // yb  oscillator 2 sweep increment (POWR)
            int32_t noiseRise = 0;     // yc  noise envelope increment during the first 32 blocks (NOIS)
            int32_t noiseFall = 0;     // yd  noise envelope factor after the switch (NDEC)
            int32_t sweepDecay1 = 0x74cb2b;   // ye  sweep decay factor of oscillator 1 (constant of the machine init)
            int32_t sweepDecay2 = 0x75fc33;   // yf  of oscillator 2
            int32_t rowA = 0;          // y10 Q row of the first resonator (always 0)
            int32_t pidxB = 0x76c;     // y11 pitch index of the all-pole pair (constant)
            int32_t dustThreshold = 0; // y12 noise level above which the dust is kicked (NTYP)
            int32_t rowB = 0;          // y13 Q row of the all-pole pair (always 0)
            int32_t noiseSwitch = 0;   // y14 blocks before the noise envelope uses noiseFall (NDEC)
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init). The phases are 48 bits (integer word
        // masked to 15 bits at every lookup, fraction word).
        struct State
        {
            int32_t sweep1 = 0, sweep2 = 0;                         // y15, y16
            int32_t noiseEnv = 0;                                   // y17
            int32_t phase1Hi = 0, phase1Lo = 0, phase2Hi = 0, phase2Lo = 0;   // y18..y1b
            int32_t fibA = 0x29a, fibB = 1;                         // y1d, y1e noise seeds
            int32_t charge = 0;                                     // y25 burst charge state
            int32_t blocks = 0;                                     // y26 blocks since the note
            int32_t f2 = 0, f1 = 0;                                 // y2a, y29 first-section output history (older, newest)
            int32_t g2 = 0, g1 = 0;                                 // y2c, y2b second-section output history
            int32_t i1 = 0, i2 = 0;                                 // y2d, y2e dust-filter input history (newest, older)
            int32_t s2 = 0, s1 = 0, t2 = 0, t1 = 0;                 // y2f, y30, y31, y32 all-pole pair histories
            int32_t gain = 0;                                       // y35 body gain
            int32_t dust = 0x7eb852;                                // y38 dust level
            std::array<int32_t, blockLength> tail{};                // filtered-noise block left in scratch by the last render
            bool operator==(const State& o) const
            {
                return sweep1 == o.sweep1 && sweep2 == o.sweep2 && noiseEnv == o.noiseEnv && phase1Hi == o.phase1Hi && phase1Lo == o.phase1Lo &&
                       phase2Hi == o.phase2Hi && phase2Lo == o.phase2Lo && fibA == o.fibA && fibB == o.fibB && charge == o.charge && blocks == o.blocks &&
                       f2 == o.f2 && f1 == o.f1 && g2 == o.g2 && g1 == o.g1 && i1 == o.i1 && i2 == o.i2 && s2 == o.s2 && s1 == o.s1 && t2 == o.t2 &&
                       t1 == o.t1 && gain == o.gain && dust == o.dust && tail == o.tail;
            }
        };
        static constexpr size_t stateWordCount = 23;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.pidx, r.bodyDecay, r.ampA, r.ampB, r.decaySwitch, r.charge, r.step1, r.step2, r.whiteLevel, r.ramp1, r.ramp2,
                                   r.noiseRise, r.noiseFall, r.sweepDecay1, r.sweepDecay2, r.pidxB, r.dustThreshold, r.noiseSwitch}) if(!validWord(w)) return false;
            return r.rowA == 0 && r.rowB == 0 && r.step1 >= 0 && r.step2 >= 0 &&
                   trxArith::pitchSupported(r.pidx, r.rowA) && trxArith::pitchSupported(r.pidxB, r.rowB);
        }

        // ---- control laws (CPU writer $201e46, eight effective 14-bit words; nominal word = 128 * knob) ----
        // The decay law DT is the analytic table (exact for the used indices 45 .. 171 and 130 .. 256). All words are written on every
        // upload; the writer has no note flag.
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0:   // PTCH
                raw.step1 = int32_t((v >> 2) + 0x7d0);
                raw.step2 = int32_t((((v * 3) >> 4) * 23 * 65 + 0x2eb800) >> 10);
                break;
            case 1:   // DEC
                raw.bodyDecay = int32_t(trxArith::decayCoefficient(uint32_t(0x82 + (v <= 0x1fff ? 0 : (v - 0x2000) >> 6))));
                raw.decaySwitch = v <= 0x1fff ? int32_t(v >> 6) : 0x80;
                break;
            case 2: raw.noiseRise = int32_t((v << 6) & 0x3fffc0); break;   // NOIS
            case 3:   // NDEC
                raw.noiseFall = int32_t(trxArith::decayCoefficient(uint32_t(0x2d + (v <= 0x1fff ? 0 : (v - 0x2000) >> 6))));
                raw.noiseSwitch = v <= 0x1fff ? int32_t(v >> 6) : 0x80;
                break;
            case 4:   // POWR
                raw.charge = int32_t(v << 7);
                raw.ramp1 = int32_t((v * v) >> 23);
                raw.ramp2 = int32_t((v * v) >> 22);
                break;
            case 5:   // TUNE
                raw.ampA = int32_t((0x7fffff - (v << 7)) >> 1);
                raw.ampB = int32_t((v << 7) >> 1);
                break;
            case 6: raw.pidx = int32_t((v >> 4) + 0x400); break;           // NTUN
            default:  // NTYP
                raw.dustThreshold = int32_t(0x7270e0 - (v << 7));
                raw.whiteLevel = int32_t(v <= 0x1fff ? (v << 7) : (v << 9) - 0x300000);
                break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i]);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out);
        }
        // FNA's defaults (not recovered): the machine descriptor's own defaults 64 32 32 96 0 0 0 0 raised to a usable snare: PTCH 64,
        // DEC 40, NOIS 64, NDEC 40, POWR 32, TUNE 32, NTUN 64, NTYP 32.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 40, 64, 40, 32, 32, 64, 32}; }
        static Raw defaultControls()
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw);
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_controls = defaultControls();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // The controls are read live by every block (the CPU re-uploads all words whenever a knob moves).
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the noise seeds and the dust level. Everything else is left as it was.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            m_state.fibA = 0x29a; m_state.fibB = 1; m_state.dust = 0x7eb852;
            return true;
        }
        // Trigger (each note): the burst charge, the noise envelope and both sweeps restart, the body gain is set to 0.631, the block counter and
        // both phases are cleared. The filters, the noise generator, the dust and the tail are not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.charge = 0; s.noiseEnv = 0; s.gain = 0x50c335; s.sweep1 = s.sweep2 = 0; s.blocks = 0;
            s.phase1Hi = s.phase1Lo = s.phase2Hi = s.phase2Lo = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, a negative block counter and phase integer words above 15 bits.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.sweep1, s.sweep2, s.noiseEnv, s.phase1Lo, s.phase2Lo, s.fibA, s.fibB, s.charge, s.blocks, s.f2, s.f1, s.g2, s.g1, s.i1, s.i2,
                                   s.s2, s.s1, s.t2, s.t1, s.gain, s.dust}) if(!validWord(w)) return false;
            for(const int32_t w : s.tail) if(!validWord(w)) return false;
            if(s.blocks < 0 || s.phase1Hi < 0 || s.phase1Hi > 0x7fff || s.phase2Hi < 0 || s.phase2Hi > 0x7fff) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared, when the tables are incomplete or when a
        // resonator index leaves the supported domain.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& c = m_controls;
            auto& s = m_state;
            Coefficients coA, coB;
            const bool burst = s.blocks <= 0;
            if(!burst && (!coefficients(tables.pitch, c.pidx, c.rowA, coA) || !coefficients(tables.pitch, c.pidxB, c.rowB, coB))) return false;
            std::array<int32_t, blockLength> body{}, noise{};
            if(burst)
            {
                // the charge ramp: x <- lim(0.976 x + charge), the block is 2 x
                int32_t x = s.charge;
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int64_t a = mpy(sweepCharge, x) + up24(c.charge);
                    x = lim(a);
                    body[k] = lim(a * 2);
                }
                s.charge = x;
                noise = s.tail;
            }
            else
            {
                std::array<int32_t, blockLength> osc1{}, osc2{};
                oscillator(tables.sine, s.sweep1, s.phase1Hi, s.phase1Lo, c.step1, c.ramp1, c.sweepDecay1, c.ampA, s.blocks, osc1.data());
                oscillator(tables.sine, s.sweep2, s.phase2Hi, s.phase2Lo, c.step2, c.ramp2, c.sweepDecay2, c.ampB, s.blocks, osc2.data());
                // 96 Fibonacci words
                std::array<int32_t, 96> fib{};
                {
                    int32_t b = s.fibA, x1 = s.fibB;
                    for(size_t k = 0; k < 48; ++k)
                    {
                        b = wrap24(int64_t(b) + x1);
                        const int32_t x0 = x1;
                        fib[2 * k] = b; x1 = b;
                        const int32_t a = wrap24(int64_t(x0) + x1);
                        fib[2 * k + 1] = a; b = x1; x1 = a;
                    }
                    s.fibA = x1; s.fibB = b;
                }
                // dust: kicked where the noise exceeds the threshold, decaying by 0.95 per sample, then modulated by noise words 32..63
                std::array<int32_t, blockLength> d{};
                {
                    int64_t a = up24(s.dust);
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        if(fib[k] > c.dustThreshold) a += up24(dustKick);
                        d[k] = lim(a);
                        a = mpy(d[k], dustDecay);
                    }
                    s.dust = lim(a);
                    for(size_t k = 0; k < blockLength; ++k) d[k] = lim(mpy(fib[32 + k], d[k]));
                    // every other sample: (d + white * noise word 64 + k) / 2, held for two samples
                    for(size_t k = 0; k < 16; ++k)
                    {
                        const int32_t v = lim((up24(d[2 * k]) + mpy(c.whiteLevel, fib[64 + k])) >> 1);
                        d[2 * k] = d[2 * k + 1] = v;
                    }
                }
                // first-section pair (zeros 0.5, -1, 0.5) and the all-pole pair on the second section delayed by two
                std::array<int32_t, blockLength> f{}, g{}, u{}, t{};
                {
                    int32_t xa = s.i2, xb = s.i1, f2 = s.f2, f1 = s.f1, g2 = s.g2, g1 = s.g1;
                    const int32_t u0 = s.g2, u1 = s.g1;
                    int32_t h2 = s.f2, h1 = s.f1;
                    for(size_t n = 0; n < blockLength; ++n)
                    {
                        const int32_t fn = highPass(coA, xa, xb, d[n], f2, f1);
                        xa = xb; xb = d[n]; f2 = f1; f1 = fn; f[n] = fn;
                        const int32_t gn = highPass(coA, h2, h1, fn, g2, g1);
                        h2 = h1; h1 = fn; g2 = g1; g1 = gn; g[n] = gn;
                    }
                    s.i2 = xa; s.i1 = xb; s.f2 = f2; s.f1 = f1; s.g2 = g2; s.g1 = g1;
                    u[0] = u0; u[1] = u1;
                    for(size_t k = 2; k < blockLength; ++k) u[k] = g[k - 2];
                    int32_t a2 = s.s2, a1 = s.s1, b2 = s.t2, b1 = s.t1;
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        const int32_t sv = allPole(coB, a2, a1, u[k]); a2 = a1; a1 = sv;
                        const int32_t tv = allPole(coB, b2, b1, sv); b2 = b1; b1 = tv; t[k] = tv;
                    }
                    s.s2 = a2; s.s1 = a1; s.t2 = b2; s.t1 = b1;
                }
                // envelope of the filtered noise, then the tone mix
                {
                    int64_t a = up24(s.noiseEnv);
                    if(s.blocks <= int32_t(noiseRiseBlocks)) a += up24(c.noiseRise);
                    const int32_t factor = s.blocks > c.noiseSwitch ? c.noiseFall : noiseHold;
                    s.noiseEnv = lim(mpy(factor, lim(a)));
                    for(size_t k = 0; k < blockLength; ++k) noise[k] = lim(mpy(s.noiseEnv, t[k]));
                }
                {
                    int32_t x0 = s.charge;
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        int64_t a = (up24(osc1[k]) >> 1) + (up24(osc2[k]) >> 1);
                        int64_t b = mpy(sweepCharge, x0);
                        x0 = lim(b);
                        a += b * 2;
                        body[k] = lim(a);
                    }
                    s.charge = x0;
                }
            }
            // the body gain: g <- lim(2 g f) per sample, f = bodyDecay after the switch
            {
                const int32_t factor = s.blocks > c.decaySwitch ? c.bodyDecay : bodyHold;
                int32_t g = s.gain;
                s.blocks = wrap24(int64_t(s.blocks) + 1);
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int64_t a = mpy(g, body[k]);
                    const int64_t b = mpy(g, factor);
                    body[k] = lim(a);
                    g = lim(b);
                }
                s.gain = g;
            }
            for(size_t k = 0; k < blockLength; ++k) output[k] = lim((up24(body[k]) + up24(noise[k])) * 2);
            s.tail = noise;
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (sweeps, phases, noise generator, noise envelope, counters, coefficient
        // words) as processWords; the dust, the four filter sections, the charge, the body gain and the mix in float (fnaTrxFloat.h). Exact renders
        // processWords, the oracle.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Float output: word / 2^23 on the oracle path.
        bool processBlock(const Tables& tables, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(tables, output);
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

        // One block in float. Output level: kOutputLevel x the original's word scale.
        static constexpr float kOutputLevel = 1.0f;
        bool processFloat(const Tables& tables, Block& output)
        {
            using namespace trxfloat;
            using mdvoice::wordD;
            using trxArith::lim; using trxArith::mpy; using trxArith::up24; using trxArith::wrap24;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& c = m_controls;
            auto& s = m_state;
            trxArith::Coefficients kA, kB;
            const bool burst = s.blocks <= 0;
            if(!burst && (!trxArith::coefficients(tables.pitch, c.pidx, c.rowA, kA) || !trxArith::coefficients(tables.pitch, c.pidxB, c.rowB, kB))) return false;
            Vec body{}, noise{};
            if(burst)
            {
                // the charge ramp: x <- lim(0.976 x + charge), the block is 2 x (integer, exact)
                int32_t x = s.charge;
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int64_t a = mpy(sweepCharge, x) + up24(c.charge);
                    x = lim(a);
                    body[k] = wordD(lim(a * 2));
                }
                s.charge = x;
                for(size_t k = 0; k < blockLength; ++k) noise[k] = wordD(s.tail[k]);
            }
            else
            {
                std::array<int32_t, blockLength> osc1{}, osc2{};
                oscillator(tables.sine, s.sweep1, s.phase1Hi, s.phase1Lo, c.step1, c.ramp1, c.sweepDecay1, c.ampA, s.blocks, osc1.data());
                oscillator(tables.sine, s.sweep2, s.phase2Hi, s.phase2Lo, c.step2, c.ramp2, c.sweepDecay2, c.ampB, s.blocks, osc2.data());
                // 96 Fibonacci words
                std::array<int32_t, 96> fib{};
                {
                    int32_t b = s.fibA, x1 = s.fibB;
                    for(size_t k = 0; k < 48; ++k)
                    {
                        b = wrap24(int64_t(b) + x1);
                        const int32_t x0 = x1;
                        fib[2 * k] = b; x1 = b;
                        const int32_t a = wrap24(int64_t(x0) + x1);
                        fib[2 * k + 1] = a; b = x1; x1 = a;
                    }
                    s.fibA = x1; s.fibB = b;
                }
                // dust (kicked where the noise exceeds the threshold, decaying by 0.95 per sample, then modulated by noise words 32..63), the filters
                Vec filtered{};
                const Cf fa(kA), fb(kB);
                const double kick = wordD(dustKick), decay = wordD(dustDecay), white = wordD(c.whiteLevel);
                struct Work { FloatState f; double dust; } work{m_float, wordD(s.dust)};
                trxfloat::limitedOrNot(work, m_hot, [&](auto limit, Peak& pk) {
                    constexpr bool L = decltype(limit)::value;
                    FloatState& f = work.f;
                    Vec d;
                    double a = work.dust;
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        if(fib[k] > c.dustThreshold) a += kick;
                        const double v = lm<L>(a, pk);
                        d[k] = v;
                        a = v * decay;
                    }
                    work.dust = lm<L>(a, pk);
                    for(size_t k = 0; k < blockLength; ++k) d[k] *= wordD(fib[32 + k]);
                    // every other sample: (d + white * noise word 64 + k) / 2, held for two samples
                    for(size_t k = 0; k < 16; ++k) { const double v = 0.5 * (d[2 * k] + white * wordD(fib[64 + k])); d[2 * k] = d[2 * k + 1] = v; }
                    double e2 = f.g.y2, e1 = f.g.y1;     // the second section's history before the block: the first two inputs of the all-pole pair
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        const double g = f.g.step<L>(fa, f.f.step<L>(fa, d[k], pk), pk);
                        const double u = e2; e2 = e1; e1 = g;
                        filtered[k] = f.t.step<L>(fb, f.s.step<L>(fb, u, pk), pk);
                    }
                });
                m_float = work.f; m_float.flush();
                s.dust = mdvoice::toWord(float(work.dust));
                // envelope of the filtered noise (integer, exact), then the tone mix
                {
                    int64_t a = up24(s.noiseEnv);
                    if(s.blocks <= int32_t(noiseRiseBlocks)) a += up24(c.noiseRise);
                    const int32_t factor = s.blocks > c.noiseSwitch ? c.noiseFall : noiseHold;
                    s.noiseEnv = lim(mpy(factor, lim(a)));
                    const double env = wordD(s.noiseEnv);
                    for(size_t k = 0; k < blockLength; ++k) noise[k] = env * filtered[k];
                }
                {
                    double x0 = wordD(s.charge);
                    const double sc = wordD(sweepCharge);
                    for(size_t k = 0; k < blockLength; ++k)
                    {
                        const double b = sc * x0;
                        x0 = b;
                        body[k] = 0.5 * wordD(osc1[k]) + 0.5 * wordD(osc2[k]) + 2.0 * b;
                    }
                    s.charge = mdvoice::toWord(float(x0));
                }
            }
            // the body gain: g <- g f per sample, f = bodyDecay after the switch
            {
                const double factor = wordD(s.blocks > c.decaySwitch ? c.bodyDecay : bodyHold);
                double g = wordD(s.gain);
                s.blocks = wrap24(int64_t(s.blocks) + 1);
                for(size_t k = 0; k < blockLength; ++k) { body[k] = mdvoice::satD(g * body[k]); g *= factor; }
                s.gain = mdvoice::toWord(float(g));
            }
            for(size_t k = 0; k < blockLength; ++k)
            {
                output[k] = float(mdvoice::satD(2.0 * (body[k] + noise[k]))) * kOutputLevel;
                s.tail[k] = mdvoice::toWord(float(noise[k]));
            }
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Hp f, g;
            trxfloat::Ap s, t;
            void flush() { f.flush(); g.flush(); s.flush(); t.flush(); }
        };
        static constexpr int32_t sweepCharge = 0x7ce567;    // 0.976: the charge ramp and its decay
        static constexpr int32_t dustKick = 0x0a3d71;       // 0.080
        static constexpr int32_t dustDecay = 0x79999a;      // 0.95
        static constexpr int32_t noiseHold = 0x7fa33a;      // noise envelope factor during the first blocks
        static constexpr int32_t bodyHold = 0x7ffb11;       // body gain factor during the first blocks
        static constexpr int32_t noiseRiseBlocks = 0x20;
        static constexpr int32_t sweepSwitch = 0xc;         // blocks during which the oscillator sweeps rise

        // One oscillator: the frequency word (step / 2 + sweep) / 16 as 48 bits, the integer word masked to 15 bits, 32 lookups.
        static void oscillator(const int32_t* sine, int32_t& sweep, int32_t& hi, int32_t& lo, int32_t step, int32_t ramp, int32_t sweepDecay, int32_t amp,
                               int32_t blocks, int32_t* out)
        {
            using namespace trxArith;
            const int64_t increment = ((up24(step) >> 1) + up24(sweep)) >> 4;
            const int64_t next = blocks > sweepSwitch ? mpy(sweepDecay, sweep) : up24(ramp) * 2 + up24(sweep);
            sweep = lim(next);
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1, keep = (uint64_t(0x7fff) << 24) | 0xffffff;
            const uint64_t inc = uint64_t(increment) & mask48;
            uint32_t index = uint32_t(hi) & 0xffffff;
            uint64_t phase = (uint64_t(index) << 24) | (uint32_t(lo) & 0xffffff);
            phase = ((phase + inc) & mask48) & keep;
            for(size_t k = 0; k < blockLength; ++k)
            {
                out[k] = lim(mpy(sine[index & 0x7fff], amp));
                if(k + 1 < blockLength) { index = uint32_t(phase >> 24) & 0xffffff; phase = ((phase + inc) & mask48) & keep; }
            }
            hi = wrap24(int64_t(phase >> 24)); lo = wrap24(int64_t(phase & 0xffffff));
        }

        Raw m_controls{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    inline TrxS2Candidate::Raw defaultTrxS2Controls() { return TrxS2Candidate::defaultControls(); }
}
