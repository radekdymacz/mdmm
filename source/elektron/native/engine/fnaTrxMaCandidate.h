#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxResonator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-MA (maracas) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-MA (maracas) machine review): integer words of 24 bits, 56-bit
    // accumulators in int64, a limiter after every accumulate. Per 32-sample block, forever (also while silent), it renders
    //   a Fibonacci noise bed through a resonant high-pass pair (stage A, the "A path"),
    //   a grain generator that scans the same noise block from its last sample to its first: a noise sample above the DAMP threshold starts a
    //   grain (a negative exponential growth, a flip and an exponential decay),
    //   the grain stream through two more resonant high-pass pairs (stages B and C, with a division by eight between them),
    //   a mix with the A path at a linearly ramping gain, and a block-counted attack / sustain / release envelope.
    //
    // The machine reads no sampled data; the pitch-indexed resonator words are supplied through Tables.
    //
    // Quirks kept on purpose (bit-exact mode): the release ramp overshoots through zero to -1.0 and stays there until the counter ends (a
    // sign-inverted full-amplitude tail, then silence); stage B reads the last two words of its input stream from two scratch words that the
    // original never writes (the product reads them as 0); the grain state words y13 and y14 are set by neither the init nor the trigger.
    //
    // The CPU writer is gated by an enable flag that a note sets and the firmware clears 94 .. 384 frames later (steps of about 96 frames, a
    // free-running timer): the words y1, y3 and y4 are written ONLY with a note, and the others only while the flag is set. The product models
    // the flag as a window of `writerWindowBlocks` (12 blocks, 384 frames: the longest lifetime observed) that a note opens; setControls takes
    // the new controls only inside the window (before the first note the window is open).
    class TrxMaCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;      // ATT SUS REV DAMP RATL RTYP TONE HARD
        static constexpr int32_t writerWindowBlocks = 12;
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        struct Tables
        {
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return pitch.valid(); }
        };

        // The eleven control words of the CPU writer (y1..yb), signed 24-bit. `rateWord` (not a record word) is the effective RATL word that
        // the writer divides by the three block counts to get the A-path gain rate; setWord keeps the rate consistent.
        struct Raw
        {
            int32_t attackBlocks = 0;     // y1 (note only)
            int32_t attackStep = 0;       // y2
            int32_t sustainBlocks = 0;    // y3 (note only)
            int32_t releaseBlocks = 0;    // y4 (note only)
            int32_t releaseStep = 0;      // y5
            int32_t threshold = 0;        // y6 grain threshold
            int32_t pidxB = 0;            // y7 stage B pitch index
            int32_t rowB = 0;             // y8 stage B Q row
            int32_t pidxC = 0;            // y9 stage C pitch index
            int32_t pidxA = 0;            // ya stage A pitch index
            int32_t gainRate = 0;         // yb A-path gain rate per block
            uint32_t rateWord = 0;
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init). Per resonant pair: {u1 newest, u1 older, w newest, w older, x newest, x older}.
        struct State
        {
            int32_t attackCount = 0, sustainCount = 0, releaseCount = 0;     // y1, y3, y4 block counters (loaded by the note)
            int32_t grainDecay = 0x7a3e22, grainGrowth = 0x450d02;           // yc, yd (set by the trigger)
            int32_t env = 0;                                                 // ye envelope level
            int32_t rowC = 0, rowA = 0x7f;                                   // yf, y10 Q rows of stages C and A (set by the init)
            int32_t gainAcc = 0;                                             // y11 A-path gain accumulator
            int32_t grainX0 = 0, grainB = 0, grainX1 = 0;                    // y12, y13, y14 grain generator
            int32_t noiseA = 0x29a, noiseB = 1;                              // y15, y16
            std::array<int32_t, 6> stageB{}, stageC{}, stageA{};             // y17..y1c, y1d..y22, y23..y28
            bool operator==(const State& o) const
            {
                return attackCount == o.attackCount && sustainCount == o.sustainCount && releaseCount == o.releaseCount && grainDecay == o.grainDecay && grainGrowth == o.grainGrowth &&
                       env == o.env && rowC == o.rowC && rowA == o.rowA && gainAcc == o.gainAcc && grainX0 == o.grainX0 && grainB == o.grainB && grainX1 == o.grainX1 &&
                       noiseA == o.noiseA && noiseB == o.noiseB && stageB == o.stageB && stageC == o.stageC && stageA == o.stageA;
            }
        };
        static constexpr size_t stateWordCount = 28;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.attackBlocks, r.attackStep, r.sustainBlocks, r.releaseBlocks, r.releaseStep, r.threshold, r.gainRate}) if(!validWord(w)) return false;
            return trxArith::pitchSupported(r.pidxA, 0x7f) && trxArith::pitchSupported(r.pidxB, r.rowB) && trxArith::pitchSupported(r.pidxC, 0);
        }

        // ---- control laws (CPU writer, eight effective 14-bit words; nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const uint32_t v = w;
            switch(index)
            {
            case 0: raw.attackBlocks = int32_t((v >> 6) + 10); raw.attackStep = int32_t(0x800000u / ((v >> 1) + 42)); break;                 // ATT
            case 1: raw.sustainBlocks = int32_t((v >> 6) + 1); break;                                                                       // SUS
            case 2: raw.releaseBlocks = int32_t((v >> 6) + 10); raw.releaseStep = int32_t(0x800000u / ((v >> 3) + 16)); break;             // REV
            case 3: raw.threshold = trxArith::wrap24(int64_t(0x783a3c) - (int64_t(v) << 7)); break;                                         // DAMP
            case 4: raw.rateWord = v; break;                                                                                                // RATL
            case 5: raw.pidxA = int32_t((v >> 4) + 0x400); break;                                                                           // RTYP
            case 6: raw.pidxB = int32_t((v >> 6) + 0x600); raw.pidxC = int32_t((v >> 6) + 0x5e0); break;                                    // TONE
            default: raw.rowB = int32_t(v >> 8); break;                                                                                     // HARD
            }
            raw.gainRate = int32_t((uint64_t(raw.rateWord) << 6) / uint32_t(raw.attackBlocks + raw.sustainBlocks + raw.releaseBlocks));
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
        // FNA's defaults (not recovered): ATT 16, SUS 8, REV 32, DAMP 64, RATL 48, RTYP 64, TONE 64, HARD 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {16, 8, 32, 64, 48, 64, 64, 64}; }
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
            m_controls = m_pending = defaultControls();
            m_window = -1;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // New controls reach the writer's words only while the enable window is open (always before the first note).
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_pending = raw;
            if(m_window != 0) m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        [[nodiscard]] int32_t writerWindow() const { return m_window; }
        // Machine-change initialisation: the noise pair, the Q rows of stages C and A, and the 18 filter words. The grain words, the counters
        // and the envelope are not touched.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.noiseA = 0x29a; s.noiseB = 1; s.rowC = 0; s.rowA = 0x7f;
            s.stageB.fill(0); s.stageC.fill(0); s.stageA.fill(0);
            m_float = {};
            return true;
        }
        // The CPU's note upload: all eleven words, the three block counters into the state, and the enable window opens.
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_controls = m_pending;
            m_state.attackCount = m_controls.attackBlocks; m_state.sustainCount = m_controls.sustainBlocks; m_state.releaseCount = m_controls.releaseBlocks;
            m_window = writerWindowBlocks;
            return true;
        }
        // Trigger: the grain constants are set; the envelope, the gain accumulator and the grain x0 clear. The noise, the filters, the grain b and x1
        // and the counters are not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.grainDecay = 0x7a3e22; s.grainGrowth = 0x450d02; s.env = 0; s.gainAcc = 0; s.grainX0 = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits and unsupported Q rows.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.attackCount, s.sustainCount, s.releaseCount, s.grainDecay, s.grainGrowth, s.env, s.gainAcc, s.grainX0, s.grainB, s.grainX1, s.noiseA, s.noiseB}) if(!validWord(w)) return false;
            for(const auto* stage : {&s.stageB, &s.stageC, &s.stageA}) for(const int32_t w : *stage) if(!validWord(w)) return false;
            if(s.rowC < 0 || s.rowC > 127 || s.rowA < 0 || s.rowA > 127) return false;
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
            Coefficients ca, cb, cc;
            if(!coefficients(tables.pitch, c.pidxA, s.rowA, ca) || !coefficients(tables.pitch, c.pidxB, c.rowB, cb) || !coefficients(tables.pitch, c.pidxC, s.rowC, cc)) return false;
            if(m_window > 0) --m_window;

            std::array<int32_t, blockLength> noise{}, tA{}, grains{}, stream{}, bOut{}, cOut{}, z{};
            // 1. noise and stage A
            {
                int32_t b = s.noiseA, x1 = s.noiseB;
                for(size_t k = 0; k < blockLength - 1; ++k) { b = wrap24(int64_t(b) + x1); const int32_t x0 = x1; noise[k] = b; x1 = b; b = x0; }
                b = wrap24(int64_t(b) + x1);
                s.noiseA = x1; s.noiseB = b; noise[blockLength - 1] = b;
            }
            stage(ca, s.stageA, noise, tA);
            // 2. the grains: the noise block is scanned from its last sample to its first
            {
                const int32_t threshold = c.threshold;
                int32_t x0 = s.grainX0, x1 = s.grainX1;
                int64_t b = up24(s.grainB);
                for(int j = int(blockLength) - 1; j >= 0; --j)
                {
                    const int32_t v = noise[size_t(j)];
                    int64_t a = 0;
                    bool grow = true;
                    if(v < threshold)
                    {
                        if(b == 0) { a = mpy(x1, x0); x0 = lim(a); grow = false; }       // the decay branch
                    }
                    else { x0 = -839; b = -(up24(v < 0 ? -int64_t(v) : int64_t(v))); x1 = s.grainGrowth; }   // a grain starts (and resets a running one)
                    if(grow)
                    {
                        a = mpy(x1, x0) + up24(x0);
                        x0 = lim(a);
                        if(!(a > b)) { b = -b; x1 = s.grainDecay; x0 = lim(b); b = 0; }  // the flip to the decay phase
                    }
                    grains[blockLength - 1 - size_t(j)] = lim(a);
                }
                s.grainB = lim(b); s.grainX0 = x0; s.grainX1 = x1;
            }
            // 3. stage B on the grain stream (its last two words come from the never-written scratch words, read as 0), divided by eight
            for(size_t k = 0; k + 2 < blockLength; ++k) stream[k] = grains[k + 2];
            stream[blockLength - 2] = stream[blockLength - 1] = 0;
            stage(cb, s.stageB, stream, bOut);
            for(auto& v : bOut) v >>= 3;
            // 4. stage C, then the mix with the A path at the ramping gain
            stage(cc, s.stageC, bOut, cOut);
            const int32_t gain = lim(up24(int64_t(s.gainAcc) + c.gainRate));
            s.gainAcc = gain;
            for(size_t i = 0; i < blockLength; ++i) z[i] = lim(up24(cOut[i]) + mpy(tA[i], gain));
            // 5. the envelope
            if(s.attackCount != 0)
            {
                s.attackCount = lim(up24(int64_t(s.attackCount) - 1));
                int64_t a = up24(s.env);
                for(size_t i = 0; i < blockLength; ++i) { a += up24(c.attackStep); const int32_t g = lim(a); output[i] = lim(mpy(z[i], g) >> 2); }
                s.env = lim(a);
            }
            else if(s.sustainCount != 0)
            {
                s.sustainCount = lim(up24(int64_t(s.sustainCount) - 1));
                for(size_t i = 0; i < blockLength; ++i) output[i] = z[i] >> 2;
            }
            else if(s.releaseCount != 0)
            {
                s.releaseCount = lim(up24(int64_t(s.releaseCount) - 1));
                int64_t a = up24(s.env);
                for(size_t i = 0; i < blockLength; ++i) { a -= up24(c.releaseStep); const int32_t g = lim(a); output[i] = lim(mpy(z[i], g) >> 2); }
                s.env = lim(a);
            }
            else output.fill(0);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (noise generator, the grain generator, block counters, envelope steps,
        // coefficient words) as processWords; the six high-pass sections, the mix and the envelope in float (fnaTrxFloat.h). Exact renders processWords.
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
            trxArith::Coefficients ka, kb, kc;
            if(!trxArith::coefficients(tables.pitch, c.pidxA, s.rowA, ka) || !trxArith::coefficients(tables.pitch, c.pidxB, c.rowB, kb) ||
               !trxArith::coefficients(tables.pitch, c.pidxC, s.rowC, kc)) return false;
            if(m_window > 0) --m_window;

            std::array<int32_t, blockLength> noise{}, grains{};
            // 1. the noise
            {
                int32_t b = s.noiseA, x1 = s.noiseB;
                for(size_t k = 0; k < blockLength - 1; ++k) { b = wrap24(int64_t(b) + x1); const int32_t x0 = x1; noise[k] = b; x1 = b; b = x0; }
                b = wrap24(int64_t(b) + x1);
                s.noiseA = x1; s.noiseB = b; noise[blockLength - 1] = b;
            }
            // 2. the grains: the noise block is scanned from its last sample to its first (integer, exact)
            {
                const int32_t threshold = c.threshold;
                int32_t x0 = s.grainX0, x1 = s.grainX1;
                int64_t b = up24(s.grainB);
                for(int j = int(blockLength) - 1; j >= 0; --j)
                {
                    const int32_t v = noise[size_t(j)];
                    int64_t a = 0;
                    bool grow = true;
                    if(v < threshold)
                    {
                        if(b == 0) { a = mpy(x1, x0); x0 = lim(a); grow = false; }       // the decay branch
                    }
                    else { x0 = -839; b = -(up24(v < 0 ? -int64_t(v) : int64_t(v))); x1 = s.grainGrowth; }   // a grain starts (and resets a running one)
                    if(grow)
                    {
                        a = mpy(x1, x0) + up24(x0);
                        x0 = lim(a);
                        if(!(a > b)) { b = -b; x1 = s.grainDecay; x0 = lim(b); b = 0; }  // the flip to the decay phase
                    }
                    grains[blockLength - 1 - size_t(j)] = lim(a);
                }
                s.grainB = lim(b); s.grainX0 = x0; s.grainX1 = x1;
            }
            // stage B reads the grain stream two samples ahead (its last two words come from the never-written scratch words, read as 0)
            Vec nz, stream;
            for(size_t k = 0; k < blockLength; ++k) nz[k] = wordD(noise[k]);
            for(size_t k = 0; k + 2 < blockLength; ++k) stream[k] = wordD(grains[k + 2]);
            stream[blockLength - 2] = stream[blockLength - 1] = 0.0;
            const int32_t gainWord = lim(up24(int64_t(s.gainAcc) + c.gainRate));
            s.gainAcc = gainWord;
            const double gain = wordD(gainWord);

            // 3. stage A on the noise, stage B on the grain stream, divided by eight, stage C; each a resonant high-pass pair with its output delayed by two samples
            Vec z{};
            const Cf fa(ka), fb(kb), fc(kc);
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState f = m_float;
                double ea2 = f.a2.y2, ea1 = f.a2.y1, eb2 = f.b2.y2, eb1 = f.b2.y1, ec2 = f.c2.y2, ec1 = f.c2.y1;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const double wa = f.a2.step<L>(fa, f.a1.step<L>(fa, nz[n], pk), pk);
                    const double wb = f.b2.step<L>(fb, f.b1.step<L>(fb, stream[n], pk), pk);
                    const double inC = eb2 * 0.125; eb2 = eb1; eb1 = wb;           // stage B's output delayed by two, divided by eight
                    const double wc = f.c2.step<L>(fc, f.c1.step<L>(fc, inC, pk), pk);
                    const double tA = ea2; ea2 = ea1; ea1 = wa;
                    const double cOut = ec2; ec2 = ec1; ec1 = wc;
                    z[n] = lm<L>(cOut + tA * gain, pk);
                }
                m_float = f;
            });
            m_float.flush();

            // 4. the envelope (integer, exact): attack, sustain, release
            if(s.attackCount != 0)
            {
                s.attackCount = lim(up24(int64_t(s.attackCount) - 1));
                int64_t a = up24(s.env);
                for(size_t i = 0; i < blockLength; ++i) { a += up24(c.attackStep); output[i] = float(z[i] * wordD(lim(a)) * 0.25) * kOutputLevel; }
                s.env = lim(a);
            }
            else if(s.sustainCount != 0)
            {
                s.sustainCount = lim(up24(int64_t(s.sustainCount) - 1));
                for(size_t i = 0; i < blockLength; ++i) output[i] = float(z[i] * 0.25) * kOutputLevel;
            }
            else if(s.releaseCount != 0)
            {
                s.releaseCount = lim(up24(int64_t(s.releaseCount) - 1));
                int64_t a = up24(s.env);
                for(size_t i = 0; i < blockLength; ++i) { a -= up24(c.releaseStep); output[i] = float(z[i] * wordD(lim(a)) * 0.25) * kOutputLevel; }
                s.env = lim(a);
            }
            else output.fill(0.0f);
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Hp a1, a2, b1, b2, c1, c2;
            void flush() { a1.flush(); a2.flush(); b1.flush(); b2.flush(); c1.flush(); c2.flush(); }
        };
        // A resonant high-pass pair on a 32-word stream; the output is the pair's output delayed by two samples.
        // st = {u newest, u older, w newest, w older, x newest, x older}.
        static void stage(const trxArith::Coefficients& c, std::array<int32_t, 6>& st, const std::array<int32_t, blockLength>& in, std::array<int32_t, blockLength>& out)
        {
            using namespace trxArith;
            int32_t u1 = st[0], u2 = st[1], w1 = st[2], w2 = st[3], x1 = st[4], x2 = st[5];
            out[0] = w2; out[1] = w1;
            for(size_t n = 0; n < blockLength; ++n)
            {
                const int32_t u = highPass(c, x2, x1, in[n], u2, u1);
                const int32_t w = highPass(c, u2, u1, u, w2, w1);
                x2 = x1; x1 = in[n]; u2 = u1; u1 = u; w2 = w1; w1 = w;
                if(n + 2 < blockLength) out[n + 2] = w;
            }
            st = {u1, u2, w1, w2, x1, x2};
        }

        Raw m_controls{}, m_pending{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        int32_t m_window = -1;
        bool m_prepared = false;
    };

    inline TrxMaCandidate::Raw defaultTrxMaControls() { return TrxMaCandidate::defaultControls(); }
}
