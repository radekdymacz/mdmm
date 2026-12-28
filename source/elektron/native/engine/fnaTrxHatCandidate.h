#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxHatTables.h"
#include "fnaTrxResonator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-CH (closed hi-hat) and TRX-OH (open hi-hat) source, written from the arithmetic specified in
    // docs/DSP-MD.md (TRX-CH (closed hi-hat) machine review) and docs/DSP-MD.md (TRX-OH (open hi-hat) machine review): integer words of 24 bits, 56-bit accumulators in int64, a limiter after
    // every accumulate. The two machines run the same DSP routine and differ only in the control writer (Variant).
    // Per 32-sample block, forever and without a start sequence (also while silent), it renders
    //   a Fibonacci noise (modulo 2^24) scaled by NOIS,
    //   six fixed square-wave oscillators (periods 114, 102, 86, 80, 58, 52 samples) added in place,
    //   a resonant all-pole pair (low-pass), a resonant second-difference high-pass and a fixed near-DC blocker,
    //   an output envelope in three phases: one full-level block per hold count, a linear ramp-down of GAP blocks, then
    //   a per-sample exponential decay.
    //
    // The windows and the pitch-indexed resonator words are supplied through Tables (engine/romTables/ or FNA's closed
    // forms). No allocation, no locks, no tables of its own.
    //
    // Quirks kept on purpose (bit-exact mode): the first window stores 144 words but is read modulo 114; a retrigger ADDS
    // 0.85 to the level (saturating); the oscillator offsets and the noise pair are never reset by a note; a linear ramp
    // longer than the level (OH, GAP >= 85) crosses zero and the exponential tail that follows is polarity-inverted.
    class TrxHatCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 5;       // GAP DEC HPF LPF MTAL
        enum class Variant : uint8_t { Closed, Open };
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. windows: the 492 concatenated window words; pitch: the resonator tables.
        struct Tables
        {
            const int32_t* windows = nullptr;
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return windows && pitch.valid(); }
        };

        // The CPU words of the voice record, signed 24-bit (y1..ya). hold and gap are written only with a note.
        struct Raw
        {
            int32_t step = 0x126;     // y1 linear fall per sample
            int32_t decay = 0;        // y2 exponential factor per sample
            int32_t pidx1 = 0;        // y3 all-pole pair pitch index
            int32_t row1 = 0x46;      // y4 its Q row
            int32_t noise = 0;        // y5 noise level
            int32_t pidx2 = 0;        // y6 high-pass pitch index
            int32_t row2 = 0x46;      // y7 its Q row
            int32_t gain = 0;         // y8 gain of the first oscillator (copied to the other five at the trigger)
            int32_t hold = 1;         // y9 note: full-level blocks
            int32_t gap = 0;          // ya note: linear-ramp blocks
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init).
        struct State
        {
            int32_t hold = 0, gap = 0;                 // y9, ya block counters
            std::array<int32_t, 5> gains{};            // yb..yf gains of oscillators 2..6 (latched at the trigger)
            int32_t level = 0;                         // y10 output level
            int32_t pidx3 = 0x30, row3 = 0;            // y11, y12 the fixed near-DC blocker
            int32_t noiseA = 0, noiseB = 1;            // y13, y14 Fibonacci pair
            int32_t s2 = 0, s1 = 0, t2 = 0, t1 = 0;    // y15..y18 all-pole histories (stage 1, stage 2; older, newer)
            int32_t hx2 = 0, hx1 = 0, hy2 = 0, hy1 = 0;   // y19..y1c high-pass 2 input and output histories
            int32_t ix2 = 0, ix1 = 0, iy2 = 0, iy1 = 0;   // y1d..y20 the blocker's
            std::array<int32_t, 6> offset{};           // y21..y26 window read offsets
            bool operator==(const State& o) const
            {
                return hold == o.hold && gap == o.gap && gains == o.gains && level == o.level && pidx3 == o.pidx3 && row3 == o.row3 &&
                       noiseA == o.noiseA && noiseB == o.noiseB && s2 == o.s2 && s1 == o.s1 && t2 == o.t2 && t1 == o.t1 &&
                       hx2 == o.hx2 && hx1 == o.hx1 && hy2 == o.hy2 && hy1 == o.hy1 && ix2 == o.ix2 && ix1 == o.ix1 &&
                       iy2 == o.iy2 && iy1 == o.iy1 && offset == o.offset;
            }
        };
        static constexpr size_t stateWordCount = 32;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            return validWord(r.step) && validWord(r.decay) && validWord(r.noise) && validWord(r.gain) &&
                   r.hold >= 0 && validWord(r.hold) && r.gap >= 0 && validWord(r.gap) &&
                   trxArith::pitchSupported(r.pidx1, r.row1) && trxArith::pitchSupported(r.pidx2, r.row2);
        }

        // ---- control laws (CPU writer, five effective 14-bit words; nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, size_t index, uint32_t w, Variant variant)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0:     // GAP: the exponential factor (the measured role of the first word)
                raw.decay = int32_t(trxArith::decayCoefficient(uint32_t(variant == Variant::Closed ? (v >> 8) + 0xe3 : ((v >> 7) & 0x1ff) + 0xe3)));
                break;
            case 1:     // DEC: the length of the linear fall in blocks
                raw.gap = variant == Variant::Closed ? int32_t(v >> 6) : int32_t(((v * 0x8889) >> 19) + 0x25);
                raw.hold = 1;
                break;
            case 2: raw.pidx2 = int32_t(((v * 0x2d83) >> 20) + 0x600); raw.row2 = 0x46; break;      // HPF
            case 3: raw.pidx1 = int32_t(((v * 0xac77) >> 22) + 0x680); raw.row1 = 0x46; break;      // LPF
            default: raw.noise = int32_t(0x80000 - 25 * v); raw.gain = int32_t(14 * v + 0x10000); break;   // MTAL
            }
            raw.step = 0x126;
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, Variant variant)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], variant);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, Variant variant)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, variant);
        }
        // FNA's defaults (not recovered): GAP 32, DEC 64, HPF 64, LPF 64, MTAL 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {32, 64, 64, 64, 64}; }
        static Raw defaultControls(Variant variant)
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw, variant);
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(double sampleRate, Variant variant = Variant::Closed)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_variant = variant;
            m_controls = defaultControls(variant);
            m_prepared = true;
            return true;
        }
        [[nodiscard]] Variant variant() const { return m_variant; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: level, noise pair, window offsets and the blocker's index and row.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.level = 0; s.noiseA = 0; s.noiseB = 1; s.offset.fill(0); s.pidx3 = 0x30; s.row3 = 0;
            return true;
        }
        // The CPU's note upload: the hold and gap counters. A parameter change does not do this. The engine calls it with the
        // controls current at the note.
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_state.hold = m_controls.hold;
            m_state.gap = m_controls.gap;
            return true;
        }
        // Trigger: the level ADDS 0.85 (saturating), the five latched gains copy the first oscillator's gain, the twelve filter
        // histories clear. The counters, the window offsets and the noise pair are not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.level = trxArith::lim(trxArith::up24(int64_t(0x6ccccd) + s.level));
            s.gains.fill(m_controls.gain);
            s.s2 = s.s1 = s.t2 = s.t1 = s.hx2 = s.hx1 = s.hy2 = s.hy1 = s.ix2 = s.ix1 = s.iy2 = s.iy1 = 0;
            m_float = {};
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, negative counters, window offsets outside their period and
        // an unsupported blocker index.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.hold, s.gap, s.level, s.noiseA, s.noiseB, s.s2, s.s1, s.t2, s.t1, s.hx2, s.hx1, s.hy2, s.hy1, s.ix2, s.ix1, s.iy2, s.iy1})
                if(!validWord(w)) return false;
            for(const int32_t w : s.gains) if(!validWord(w)) return false;
            if(s.hold < 0 || s.gap < 0 || !trxArith::pitchSupported(s.pidx3, s.row3)) return false;
            for(size_t k = 0; k < TrxHatFnaTables::windowCount; ++k)
                if(s.offset[k] < 0 || size_t(s.offset[k]) >= TrxHatFnaTables::period[k]) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared, when the tables are
        // incomplete or when a resonator index leaves the supported domain.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            Coefficients c1, c2, c3;
            if(!coefficients(tables.pitch, m_controls.pidx1, m_controls.row1, c1) || !coefficients(tables.pitch, m_controls.pidx2, m_controls.row2, c2) ||
               !coefficients(tables.pitch, m_state.pidx3, m_state.row3, c3)) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            std::array<int32_t, blockLength> x{};

            // 1. noise: 32 Fibonacci words modulo 2^24; the pair advances by 32 steps
            {
                int32_t b = s.noiseA, x1 = s.noiseB;
                for(size_t k = 0; k < blockLength - 1; ++k) { b = wrap24(int64_t(b) + x1); const int32_t x0 = x1; x[k] = b; x1 = b; b = x0; }
                b = wrap24(int64_t(b) + x1);
                s.noiseA = x1; s.noiseB = b; x[blockLength - 1] = b;
                for(auto& v : x) v = lim(mpy(c.noise, v));
            }
            // 2. six windows, added in place; the first one has the live gain, the others the latched ones
            for(size_t k = 0; k < TrxHatFnaTables::windowCount; ++k)
            {
                const int32_t gain = k == 0 ? c.gain : s.gains[k - 1];
                const int32_t* window = tables.windows + TrxHatFnaTables::base[k];
                const int32_t period = int32_t(TrxHatFnaTables::period[k]);
                int32_t pos = s.offset[k];
                for(size_t i = 0; i < blockLength; ++i)
                {
                    x[i] = lim(mpy(window[pos], gain) + up24(x[i]));
                    if(++pos == period) pos = 0;
                }
                s.offset[k] = pos;
            }
            // 3. the all-pole pair
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t a = allPole(c1, s.s2, s.s1, x[i]); s.s2 = s.s1; s.s1 = a;
                const int32_t b = allPole(c1, s.t2, s.t1, a); s.t2 = s.t1; s.t1 = b;
                x[i] = b;
            }
            // 4. the high-pass and the blocker
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t in = x[i];
                const int32_t y = highPass(c2, s.hx2, s.hx1, in, s.hy2, s.hy1);
                s.hx2 = s.hx1; s.hx1 = in; s.hy2 = s.hy1; s.hy1 = y;
                const int32_t z = highPass(c3, s.ix2, s.ix1, y, s.iy2, s.iy1);
                s.ix2 = s.ix1; s.ix1 = y; s.iy2 = s.iy1; s.iy1 = z;
                x[i] = z;
            }
            // 5. the envelope: hold blocks at the level, then a linear fall, then the exponential decay
            if(s.hold != 0)
            {
                s.hold = wrap24(int64_t(s.hold) - 1);
                for(size_t i = 0; i < blockLength; ++i) output[i] = lim(mpy(s.level, x[i]) >> 1);
            }
            else if(s.gap != 0)
            {
                s.gap = wrap24(int64_t(s.gap) - 1);
                int64_t b = up24(s.level);
                int32_t y1 = s.level;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    b -= up24(c.step);
                    output[i] = lim(mpy(y1, x[i]) >> 1);
                    y1 = lim(b);
                }
                s.level = lim(b);
            }
            else
            {
                int32_t y1 = s.level;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t b = mpy(c.decay, y1);
                    output[i] = lim(mpy(y1, x[i]) >> 1);
                    y1 = lim(b);
                }
                s.level = y1;
            }
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (noise generator, window offsets, envelope counters and levels, coefficient
        // words) as processWords, the windows and the four filter sections in float in one sample loop (fnaTrxFloat.h); Exact renders processWords, the oracle.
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
            if(!m_prepared || !tables.valid()) return false;
            trxArith::Coefficients k1, k2, k3;
            if(!trxArith::coefficients(tables.pitch, m_controls.pidx1, m_controls.row1, k1) || !trxArith::coefficients(tables.pitch, m_controls.pidx2, m_controls.row2, k2) ||
               !trxArith::coefficients(tables.pitch, m_state.pidx3, m_state.row3, k3)) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            using trxArith::lim; using trxArith::mpy; using trxArith::up24; using trxArith::wrap24;

            // 1. noise: 32 Fibonacci words modulo 2^24 scaled by NOIS (the pair advances by 32 steps), then the six windows
            Vec x{};
            {
                int32_t b = s.noiseA, x1 = s.noiseB;
                const double level = wordD(c.noise) * mdvoice::wordScaleD;
                for(size_t k = 0; k < blockLength - 1; ++k) { b = wrap24(int64_t(b) + x1); const int32_t x0 = x1; x[k] = double(b) * level; x1 = b; b = x0; }
                b = wrap24(int64_t(b) + x1);
                s.noiseA = x1; s.noiseB = b; x[blockLength - 1] = double(b) * level;
            }
            const std::array<int32_t, TrxHatFnaTables::windowCount> gains{c.gain, s.gains[0], s.gains[1], s.gains[2], s.gains[3], s.gains[4]};
            windowSum(tables.windows, gains, s.offset, x);

            // 2. the envelope (integer, exact: hold blocks at the level, a linear fall, then the exponential decay), the level before each sample scales it
            Vec env{};
            if(s.hold != 0)
            {
                s.hold = wrap24(int64_t(s.hold) - 1);
                env.fill(wordD(s.level) * 0.5);
            }
            else if(s.gap != 0)
            {
                s.gap = wrap24(int64_t(s.gap) - 1);
                int64_t b = up24(s.level);
                int32_t y1 = s.level;
                for(size_t i = 0; i < blockLength; ++i) { b -= up24(c.step); env[i] = wordD(y1) * 0.5; y1 = lim(b); }
                s.level = lim(b);
            }
            else
            {
                int32_t y1 = s.level;
                for(size_t i = 0; i < blockLength; ++i) { env[i] = wordD(y1) * 0.5; y1 = lim(mpy(c.decay, y1)); }
                s.level = y1;
            }

            // 3. the all-pole pair, the high-pass and the blocker, one sample loop
            const Cf f1(k1), f2(k2), f3(k3);
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState f = m_float;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const double a = f.p1.step<L>(f1, x[i], pk);
                    const double b = f.p2.step<L>(f1, a, pk);
                    const double y = f.h1.step<L>(f2, b, pk);
                    const double z = f.h2.step<L>(f3, y, pk);
                    output[i] = float(z * env[i]);
                }
                m_float = f;
            });
            m_float.flush();
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(mdvoice::sat(output[i])) * kOutputLevel;
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Ap p1, p2;
            trxfloat::Hp h1, h2;
            void flush() { p1.flush(); p2.flush(); h1.flush(); h2.flush(); }
        };
        Raw m_controls{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        Variant m_variant = Variant::Closed;
        bool m_prepared = false;
    };

    // FNA's default TRX-CH and TRX-OH controls: the default knobs through each machine's control laws.
    inline TrxHatCandidate::Raw defaultTrxChControls() { return TrxHatCandidate::defaultControls(TrxHatCandidate::Variant::Closed); }
    inline TrxHatCandidate::Raw defaultTrxOhControls() { return TrxHatCandidate::defaultControls(TrxHatCandidate::Variant::Open); }
}
