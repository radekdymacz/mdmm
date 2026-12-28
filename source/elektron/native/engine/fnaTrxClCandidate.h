#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxResonator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-CL (claves) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-CL (claves) machine review): integer words of 24 bits, 56-bit
    // accumulators in int64, a limiter after every accumulate. Per 32-sample block, forever (also while silent), it renders
    //   a click plateau (a DC step of level CLIC lasting DUAL samples) followed, within the same block, by a sine oscillator (PTCH),
    //   a second sine oscillator (TUNE) mixed in from sample 0,
    //   the sum hard-limited to 24 bits and multiplied by an exponential envelope (scale 1/8),
    //   two cascaded identical resonant second-difference high-pass sections whose output, delayed by two samples, is the voice.
    //
    // The sine table (32768 words) and the pitch-indexed resonator words are supplied through Tables.
    //
    // Quirks kept on purpose (bit-exact mode): inside the oscillator loop the original reuses a data register, so from the second sample of
    // a block the low 24 bits of the phase increment are the previous sine sample; the block in which the plateau ends advances the first
    // oscillator by an integer step 32 - plateau; the first oscillator does not advance during a plateau longer than a block.
    //
    // All eight CPU words are written ONLY with a note (the original's writer returns without uploading otherwise), so a parameter change
    // reaches the voice at the next note: setControls stores the controls, latchNote() loads them.
    class TrxClCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t parameterCount = 6;      // PTCH DEC DUAL ENH TUNE CLIC
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        struct Tables
        {
            const int32_t* sine = nullptr;
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return sine && pitch.valid(); }
        };

        // The eight control words the CPU writes with a note (y1..y8), signed 24-bit.
        struct Raw
        {
            int32_t decay = 0;        // y1 envelope factor per sample
            int32_t plateau = 0;      // y2 click plateau length in samples (consumed by the blocks)
            int32_t step1 = 0;        // y3 first oscillator phase step word (step = word / 2)
            int32_t step2 = 0;        // y4 second oscillator phase step word
            int32_t pidx = 0;         // y5 resonator pitch index
            int32_t row = 0;          // y6 its Q row
            int32_t gain2 = 0;        // y7 second oscillator gain
            int32_t click = 0;        // y8 plateau (click) level, <= 0
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init). The phases are 48 bits: an integer word and a
        // fraction word, both held as signed 24-bit patterns (the integer word is masked to 15 bits at every lookup).
        struct State
        {
            int32_t plateau = 0;                                           // y2 samples of plateau left
            int32_t env = 0;                                               // y9 envelope level
            int32_t phase1Hi = 0, phase1Lo = 0, phase2Hi = 0, phase2Lo = 0;   // ya..yd
            int32_t a1 = 0, a2 = 0;                                        // ye, yf first section output (newest, older)
            int32_t b1 = 0, b2 = 0;                                        // y10, y11 second section output
            int32_t x1 = 0, x2 = 0;                                        // y12, y13 input history
            bool operator==(const State& o) const
            {
                return plateau == o.plateau && env == o.env && phase1Hi == o.phase1Hi && phase1Lo == o.phase1Lo && phase2Hi == o.phase2Hi && phase2Lo == o.phase2Lo &&
                       a1 == o.a1 && a2 == o.a2 && b1 == o.b1 && b2 == o.b2 && x1 == o.x1 && x2 == o.x2;
            }
        };
        static constexpr size_t stateWordCount = 12;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.decay, r.plateau, r.step1, r.step2, r.gain2, r.click}) if(!validWord(w)) return false;
            return r.plateau >= 0 && trxArith::pitchSupported(r.pidx, r.row);
        }

        // ---- control laws (CPU writer, six effective 14-bit words; nominal word = 128 * knob) ----
        // The decay law DT is the analytic table (exact for the used indices 200 .. 359).
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const uint32_t v = w;
            switch(index)
            {
            case 0: raw.step1 = int32_t(v / 5 + 0x578); raw.pidx = int32_t(v / 41 + 0x458); break;                              // PTCH
            case 1: raw.decay = int32_t(trxArith::decayCoefficient(((v * 0x28u) >> 12) + 200)); break;                          // DEC
            case 2: raw.plateau = int32_t((v + 500) >> 5); break;                                                              // DUAL
            case 3: raw.row = int32_t((v >> 8) + 0x40); break;                                                                  // ENH
            case 4: raw.step2 = int32_t(v / 5 + 0x578); raw.gain2 = int32_t((v << 8) + 0x100000); break;                        // TUNE
            default: raw.click = -int32_t(v << 9); break;                                                                       // CLIC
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
        // FNA's defaults (not recovered): PTCH 64 (2 kHz), DEC 64, DUAL 32, ENH 32, TUNE 64, CLIC 32.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 32, 32, 64, 32}; }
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
            m_controls = m_record = defaultControls();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Stores the controls; the voice sees them at the next note (latchNote).
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        [[nodiscard]] const Raw& record() const { return m_record; }
        // Machine-change initialisation: the envelope and the six filter words. The phases are not touched.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = 0; s.a1 = s.a2 = s.b1 = s.b2 = s.x1 = s.x2 = 0;
            m_float = {};
            return true;
        }
        // The CPU's note upload: all eight words (the plateau length goes into the state, where the blocks consume it).
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_record = m_controls;
            m_state.plateau = m_record.plateau;
            return true;
        }
        // Trigger: the envelope ADDS 0.631 (saturating) and both oscillator phases restart. The filters and the plateau are not touched.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = trxArith::lim(trxArith::up24(int64_t(0x50c335) + s.env));
            s.phase1Hi = s.phase1Lo = s.phase2Hi = s.phase2Lo = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits and a plateau below 0.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.plateau, s.env, s.phase1Hi, s.phase1Lo, s.phase2Hi, s.phase2Lo, s.a1, s.a2, s.b1, s.b2, s.x1, s.x2}) if(!validWord(w)) return false;
            if(s.plateau < 0) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared, when the tables are incomplete or when the
        // resonator index leaves the supported domain.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& c = m_record;
            Coefficients co;
            if(!coefficients(tables.pitch, c.pidx, c.row, co)) return false;
            auto& s = m_state;
            std::array<int32_t, blockLength> first{}, second{};
            // 1. the first oscillator or the click plateau
            if(s.plateau == 0) oscillator(tables.sine, s.phase1Hi, s.phase1Lo, c.step1 >> 1, (c.step1 & 1) << 23, first.data(), blockLength);
            else if(s.plateau <= int32_t(blockLength))
            {
                const size_t plateau = size_t(s.plateau), n = blockLength - plateau;
                for(size_t i = 0; i < plateau; ++i) first[i] = c.click;
                oscillator(tables.sine, s.phase1Hi, s.phase1Lo, int32_t(n), 0, first.data() + plateau, n);
                s.plateau = 0;
            }
            else
            {
                first.fill(c.click);
                s.plateau = lim(up24(int64_t(s.plateau) - int64_t(blockLength)));
            }
            // 2. the second oscillator, scaled by its gain
            oscillator(tables.sine, s.phase2Hi, s.phase2Lo, c.step2 >> 1, (c.step2 & 1) << 23, second.data(), blockLength);
            for(auto& v : second) v = lim(mpy(c.gain2, v));
            // 3. the sum (limited) times the envelope, divided by eight; the envelope falls by DEC per sample
            {
                int32_t e = s.env;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t sum = lim(up24(int64_t(first[i]) + second[i]));
                    second[i] = lim(mpy(e, sum) >> 3);
                    e = lim(mpy(e, c.decay));
                }
                s.env = e;
            }
            // 4. two cascaded resonant high-pass sections; the voice is the second section's output delayed by two samples
            {
                int32_t xa = s.x2, xb = s.x1, a2 = s.a2, a1 = s.a1, b2 = s.b2, b1 = s.b1;
                std::array<int32_t, blockLength> filtered{};
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int32_t x = second[n];
                    const int32_t a = highPass(co, xa, xb, x, a2, a1);
                    const int32_t b = highPass(co, a2, a1, a, b2, b1);
                    filtered[n] = b; xa = xb; xb = x; a2 = a1; a1 = a; b2 = b1; b1 = b;
                }
                output[0] = s.b2; output[1] = s.b1;
                for(size_t i = 2; i < blockLength; ++i) output[i] = filtered[i - 2];
                s.x2 = xa; s.x1 = xb; s.a2 = a2; s.a1 = a1; s.b2 = b2; s.b1 = b1;
            }
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (oscillator phases, plateau, coefficient words) as processWords; the mix, the
        // envelope and the two high-pass sections in float (fnaTrxFloat.h). Exact renders processWords, the oracle.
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
            using trxArith::lim; using trxArith::mpy; using trxArith::up24;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& c = m_record;
            trxArith::Coefficients ko;
            if(!trxArith::coefficients(tables.pitch, c.pidx, c.row, ko)) return false;
            auto& s = m_state;
            std::array<int32_t, blockLength> first{}, second{};
            // 1. the first oscillator or the click plateau (integer, exact)
            if(s.plateau == 0) oscillator(tables.sine, s.phase1Hi, s.phase1Lo, c.step1 >> 1, (c.step1 & 1) << 23, first.data(), blockLength);
            else if(s.plateau <= int32_t(blockLength))
            {
                const size_t plateau = size_t(s.plateau), n = blockLength - plateau;
                for(size_t i = 0; i < plateau; ++i) first[i] = c.click;
                oscillator(tables.sine, s.phase1Hi, s.phase1Lo, int32_t(n), 0, first.data() + plateau, n);
                s.plateau = 0;
            }
            else
            {
                first.fill(c.click);
                s.plateau = lim(up24(int64_t(s.plateau) - int64_t(blockLength)));
            }
            // 2. the second oscillator, scaled by its gain
            oscillator(tables.sine, s.phase2Hi, s.phase2Lo, c.step2 >> 1, (c.step2 & 1) << 23, second.data(), blockLength);
            // 3. the sum (limited) times the envelope, divided by eight; the envelope falls by DEC per sample
            Vec x;
            {
                const double g2 = wordD(c.gain2), decay = wordD(c.decay);
                double e = wordD(s.env);
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const double sum = mdvoice::satD(wordD(first[i]) + g2 * wordD(second[i]));
                    x[i] = e * sum * 0.125;
                    e *= decay;
                }
                s.env = mdvoice::toWord(float(e));
            }
            // 4. two cascaded resonant high-pass sections; the voice is the second section's output delayed by two samples
            const Cf f(ko);
            Vec out{};
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState st = m_float;
                double e2 = st.b.y2, e1 = st.b.y1;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const double b = st.b.step<L>(f, st.a.step<L>(f, x[n], pk), pk);
                    out[n] = e2; e2 = e1; e1 = b;
                }
                m_float = st;
            });
            m_float.flush();
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(out[i]) * kOutputLevel;
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Hp a, b;
            void flush() { a.flush(); b.flush(); }
        };
        // The 48-bit phase oscillator with the register-reuse quirk: the integer word is masked to 15 bits before the add, the add uses the
        // step's integer word and a fraction word that every sine read overwrites with the sample just read.
        static void oscillator(const int32_t* sine, int32_t& hi, int32_t& lo, int32_t stepHi, int32_t stepLo, int32_t* out, size_t n)
        {
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
            uint64_t b = (uint64_t(uint32_t(hi) & 0xffffff) << 24) | (uint32_t(lo) & 0xffffff);
            uint32_t x0 = uint32_t(stepLo) & 0xffffff;
            const uint64_t x1 = uint32_t(stepHi) & 0xffffff;
            for(size_t i = 0; i < n; ++i)
            {
                b &= ~(uint64_t(0xff8000) << 24);
                const uint32_t index = uint32_t(b >> 24) & 0x7fff;
                b = (b + ((x1 << 24) | x0)) & mask48;
                const int32_t sample = sine[index];
                out[i] = sample;
                x0 = uint32_t(sample) & 0xffffff;
            }
            hi = trxArith::wrap24(int64_t(b >> 24)); lo = trxArith::wrap24(int64_t(b & 0xffffff));
        }

        Raw m_controls{}, m_record{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    inline TrxClCandidate::Raw defaultTrxClControls() { return TrxClCandidate::defaultControls(); }
}
