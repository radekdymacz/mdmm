#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxResonator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-CB (cowbell) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-CB (cowbell) machine review): integer words of 24 bits,
    // 56-bit accumulators in int64, a limiter after every accumulate. Two sine oscillators (a base pair of pitches, one pushed
    // down and one up by a decaying "bump" term) are hard-clipped to +-0x7ffcb9, scaled by a shared exponential envelope and a
    // gain each, and run through their own two cascaded identical resonant second-difference high-pass sections; the sum, divided
    // by four, is the output delayed by two samples. After a trigger the voice plays one block that decays the last output, two
    // silent blocks and then the voice.
    //
    // The sine table (32768 words) and the pitch-indexed resonator words are supplied through Tables; the decay law reads a table of
    // CPU data (the original's, engine/romTables/, or FNA's curve) through the control law only.
    //
    // All eleven CPU words are written by every upload (a note or a parameter change); the bump start is one of them, so a change
    // of the controls re-arms the bump (setControls does that when any word differs from the last controls).
    class TrxCbCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t parameterCount = 6;      // PTCH DEC ENH DAMP TONE BUMP
        static constexpr size_t decayTableFirst = 612, decayTableLength = 300;   // DT[612 .. 911]
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. sine: 32768 signed 24-bit words; pitch: the resonator tables.
        struct Tables
        {
            const int32_t* sine = nullptr;
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return sine && pitch.valid(); }
        };

        // The eleven control words of the CPU upload (y1..yb), signed 24-bit.
        struct Raw
        {
            int32_t decay = 0;        // y1 envelope factor per block
            int32_t bumpDecay = 0;    // y2 bump decay per block
            int32_t step1 = 0;        // y3 first oscillator base step (table units of 1/32768 cycle, halved per sample)
            int32_t step2 = 0;        // y4 second oscillator base step
            int32_t gain1 = 0;        // y5 first oscillator gain
            int32_t gain2 = 0;        // y6 second oscillator gain
            int32_t clip1 = 0;        // y7 first clip threshold
            int32_t clip2 = 0;        // y8 second clip threshold
            int32_t pidx1 = 0;        // y9 first filter pitch index
            int32_t pidx2 = 0;        // ya second filter pitch index
            int32_t bump = 0;         // yb bump start (the state decays it)
            bool operator==(const Raw& o) const
            {
                return decay == o.decay && bumpDecay == o.bumpDecay && step1 == o.step1 && step2 == o.step2 && gain1 == o.gain1 && gain2 == o.gain2 &&
                       clip1 == o.clip1 && clip2 == o.clip2 && pidx1 == o.pidx1 && pidx2 == o.pidx2 && bump == o.bump;
            }
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init). Phases are 48 bits: the integer
        // word is masked to 15 bits after every add (so 0 .. 32767 in a reachable state), the fraction word is 24 bits unsigned.
        struct State
        {
            int32_t bump = 0;                      // yb bump level (re-armed by an upload)
            int32_t row1 = 0x7f, row2 = 0x7f;      // yc, yd Q rows of the two filters
            int32_t count = 0;                     // ye blocks left of the start sequence, 3 .. 0
            int32_t env = 0;                       // yf envelope level
            int32_t phase1Hi = 0, phase1Lo = 0, phase2Hi = 0, phase2Lo = 0;   // y10..y13
            int32_t last = 0;                      // y14 last output of the main path
            int32_t w1 = 0, w2 = 0, z1 = 0, z2 = 0, x1 = 0, x2 = 0;           // y15..y1a filter 1: stage 1 out (newer, older), stage 2 out, input
            int32_t v1 = 0, v2 = 0, u1 = 0, u2 = 0, xx1 = 0, xx2 = 0;         // y1b..y20 filter 2
            bool operator==(const State& o) const
            {
                return bump == o.bump && row1 == o.row1 && row2 == o.row2 && count == o.count && env == o.env && phase1Hi == o.phase1Hi && phase1Lo == o.phase1Lo &&
                       phase2Hi == o.phase2Hi && phase2Lo == o.phase2Lo && last == o.last && w1 == o.w1 && w2 == o.w2 && z1 == o.z1 && z2 == o.z2 && x1 == o.x1 && x2 == o.x2 &&
                       v1 == o.v1 && v2 == o.v2 && u1 == o.u1 && u2 == o.u2 && xx1 == o.xx1 && xx2 == o.xx2;
            }
        };
        static constexpr size_t stateWordCount = 22;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.decay, r.bumpDecay, r.step1, r.step2, r.gain1, r.gain2, r.clip1, r.clip2, r.bump}) if(!validWord(w)) return false;
            return trxArith::pitchSupported(r.pidx1, 0x7f) && trxArith::pitchSupported(r.pidx2, 0x7f);
        }

        // ---- control laws (CPU writer, six effective 14-bit words; nominal word = 128 * knob) ----
        // `decayTable` is the 300-word law DT[612 .. 911] (original CPU data or FNA's curve): the DEC and BUMP parameters read it.
        static bool setWord(Raw& raw, size_t index, uint32_t w, const int32_t* decayTable)
        {
            if(index >= parameterCount || w > 16383 || !decayTable) return false;
            const uint32_t v = w;
            switch(index)
            {
            case 0:     // PTCH: the two base steps
            {
                const uint32_t t = (v * 0x51d1u) >> 16;
                raw.step1 = int32_t((((t + (((v - t) & 0xffffu) >> 1)) >> 6)) + 0x2c7);
                raw.step2 = int32_t((((v >> 1) * 0xc7cfu) >> 21) + 0x3d7);
                break;
            }
            case 1: raw.decay = decayTable[0x2dc + ((v * 0x2du) >> 12) - decayTableFirst]; break;                      // DEC
            case 2: raw.pidx1 = raw.pidx2 = int32_t(0x4e2 - int32_t(v >> 7)); break;                                     // ENH
            case 3: raw.clip1 = raw.clip2 = int32_t(0x1e0000 + v * 0x180u); break;                                       // DAMP
            case 4: raw.gain1 = int32_t(0x5fffff - int32_t(v << 8)); raw.gain2 = int32_t(0x200000 + (v << 8)); break;   // TONE
            default:                                                                                                    // BUMP
                raw.bumpDecay = decayTable[0x264 + ((v * 0x24u) >> 12) - decayTableFirst];
                raw.bump = int32_t((v * 0xaaabu) >> 17);
                break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const int32_t* decayTable)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) if(!setWord(next, i, words[i], decayTable)) return false;
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, const int32_t* decayTable)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, decayTable);
        }
        // FNA's defaults (not recovered): PTCH 64 (535 / 728 Hz), DEC 64, ENH 64, DAMP 64, TONE 64, BUMP 32.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64, 64, 32}; }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_prepared = true;
            m_controls = {};
            m_controls.pidx1 = m_controls.pidx2 = 0x4a2;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Every upload writes all eleven words, including the bump start: a controls change re-arms the bump.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            if(!(raw == m_controls)) m_state.bump = raw.bump;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: both phases, the two filter rows (0x7f) and the twelve filter words. The envelope, the start counter,
        // the last output and the bump are not touched.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.phase1Hi = s.phase1Lo = s.phase2Hi = s.phase2Lo = 0; s.row1 = s.row2 = 0x7f;
            s.w1 = s.w2 = s.z1 = s.z2 = s.x1 = s.x2 = 0; s.v1 = s.v2 = s.u1 = s.u2 = s.xx1 = s.xx2 = 0;
            m_float = {};
            return true;
        }
        // The CPU's note upload writes the bump with the other ten words.
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_state.bump = m_controls.bump;
            return true;
        }
        // Trigger: the envelope ADDS 0.631 (saturating) and the start counter is set to 3. The phases, the filters and the last output are kept.
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state.env = trxArith::lim(trxArith::up24(int64_t(0x50c335) + m_state.env));
            m_state.count = 3;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, a phase integer part beyond 15 bits, a fraction word below 0 or beyond 24
        // bits and an unsupported filter row.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.bump, s.count, s.env, s.last, s.w1, s.w2, s.z1, s.z2, s.x1, s.x2, s.v1, s.v2, s.u1, s.u2, s.xx1, s.xx2}) if(!validWord(w)) return false;
            for(const int32_t h : {s.phase1Hi, s.phase2Hi}) if(h < 0 || h > 0x7fff) return false;
            for(const int32_t l : {s.phase1Lo, s.phase2Lo}) if(l < 0 || l > 0xffffff) return false;
            if(s.row1 < 0 || s.row1 > 127 || s.row2 < 0 || s.row2 > 127) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared, when the tables are incomplete
        // or when a resonator index leaves the supported domain.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& c = m_controls;
            Coefficients c1, c2;
            if(!coefficients(tables.pitch, c.pidx1, m_state.row1, c1) || !coefficients(tables.pitch, c.pidx2, m_state.row2, c2)) return false;
            auto& s = m_state;

            if(s.count != 0)
            {
                s.count = wrap24(int64_t(s.count) - 1);
                if(s.count == 0 || s.count == 1) { output.fill(0); return true; }     // two silent blocks
                int32_t x = s.last;                                                       // the first block after a trigger: the fade of the last output
                for(auto& out : output) { x = lim(mpy(x, 0x733333)); out = x; }
                return true;
            }

            std::array<int32_t, blockLength> sine1{}, sine2{}, f1{}, f2{};
            const int64_t bump = s.bump;
            const int64_t step1 = ((int64_t(c.step1) - bump) * 16777216) >> 1, step2 = ((int64_t(c.step2) + bump) * 16777216) >> 1;
            oscillator(tables.sine, s.phase1Hi, s.phase1Lo, step1, sine1);
            oscillator(tables.sine, s.phase2Hi, s.phase2Lo, step2, sine2);
            s.bump = lim(mpy(c.bumpDecay, s.bump));
            const auto clip = [](std::array<int32_t, blockLength>& x, int32_t threshold) {
                for(auto& v : x)
                {
                    int32_t b = v;
                    if(v > threshold) b = 0x7ffcb9;
                    if(-int64_t(v) > threshold) b = -0x7ffcb9;
                    v = b;
                }
            };
            clip(sine1, c.clip1); clip(sine2, c.clip2);
            const int32_t a1 = lim(mpy(s.env, c.gain1)), a2 = lim(mpy(s.env, c.gain2));
            for(size_t i = 0; i < blockLength; ++i) { sine1[i] = lim(mpy(sine1[i], a1)); sine2[i] = lim(mpy(sine2[i], a2)); }
            s.env = lim(mpy(s.env, c.decay));

            const int32_t head1[2] = {s.z2, s.z1}, head2[2] = {s.u2, s.u1};       // the stage-2 histories before the block lead the delayed output
            cascade(c1, s.x1, s.x2, s.w1, s.w2, s.z1, s.z2, sine1, f1);
            cascade(c2, s.xx1, s.xx2, s.v1, s.v2, s.u1, s.u2, sine2, f2);
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t a = k < 2 ? head1[k] : f1[k - 2], b = k < 2 ? head2[k] : f2[k - 2];
                output[k] = lim((int64_t(a) + b) * 4194304);       // << 22: (a + b) / 4
            }
            s.last = output[blockLength - 1];
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (oscillator phases, bump, envelope, clip thresholds, coefficient words) as
        // processWords; the amplitudes and the four high-pass sections in float in one sample loop (fnaTrxFloat.h). Exact renders processWords, the oracle.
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
            trxArith::Coefficients k1, k2;
            if(!trxArith::coefficients(tables.pitch, c.pidx1, m_state.row1, k1) || !trxArith::coefficients(tables.pitch, c.pidx2, m_state.row2, k2)) return false;
            auto& s = m_state;

            if(s.count != 0)
            {
                s.count = wrap24(int64_t(s.count) - 1);
                if(s.count == 0 || s.count == 1) { output.fill(0.0f); return true; }     // two silent blocks
                double x = wordD(s.last);                                                   // the first block after a trigger: the fade of the last output
                const double fade = wordD(0x733333);
                for(auto& out : output) { x *= fade; out = float(x) * kOutputLevel; }
                return true;
            }

            std::array<int32_t, blockLength> sine1{}, sine2{};
            const int64_t bump = s.bump;
            const int64_t step1 = ((int64_t(c.step1) - bump) * 16777216) >> 1, step2 = ((int64_t(c.step2) + bump) * 16777216) >> 1;
            oscillator(tables.sine, s.phase1Hi, s.phase1Lo, step1, sine1);
            oscillator(tables.sine, s.phase2Hi, s.phase2Lo, step2, sine2);
            s.bump = lim(mpy(c.bumpDecay, s.bump));
            const auto clip = [](std::array<int32_t, blockLength>& x, int32_t threshold) {
                for(auto& v : x)
                {
                    int32_t b = v;
                    if(v > threshold) b = 0x7ffcb9;
                    if(-int64_t(v) > threshold) b = -0x7ffcb9;
                    v = b;
                }
            };
            clip(sine1, c.clip1); clip(sine2, c.clip2);
            const double a1 = wordD(lim(mpy(s.env, c.gain1))), a2 = wordD(lim(mpy(s.env, c.gain2)));
            s.env = lim(mpy(s.env, c.decay));

            const Cf f1(k1), f2(k2);
            Vec sum{};
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState f = m_float;
                double e1 = f.z2.y2, e2 = f.z2.y1, g1 = f.y2.y2, g2 = f.y2.y1;     // the second sections' histories before the block: the first two outputs
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const double za = f.z2.step<L>(f1, f.z1.step<L>(f1, wordD(sine1[k]) * a1, pk), pk);
                    const double zb = f.y2.step<L>(f2, f.y1.step<L>(f2, wordD(sine2[k]) * a2, pk), pk);
                    const double da = e1, db = g1;
                    e1 = e2; e2 = za; g1 = g2; g2 = zb;
                    sum[k] = (da + db) * 0.25;
                }
                m_float = f;
            });
            m_float.flush();
            for(size_t k = 0; k < blockLength; ++k) output[k] = float(mdvoice::satD(sum[k])) * kOutputLevel;
            s.last = mdvoice::toWord(output[blockLength - 1]);
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Hp z1, z2, y1, y2;     // filter 1: sections 1 and 2; filter 2: sections 1 and 2
            void flush() { z1.flush(); z2.flush(); y1.flush(); y2.flush(); }
        };
        // 48-bit phase: sample 0 reads the table at the stored integer word, then every add is followed by masking the integer word to 15 bits.
        static void oscillator(const int32_t* sine, int32_t& hi, int32_t& lo, int64_t step, std::array<int32_t, blockLength>& out)
        {
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
            const uint64_t increment = uint64_t(step) & mask48;
            uint64_t p = (uint64_t(uint32_t(hi) & 0xffffff) << 24) | (uint32_t(lo) & 0xffffff);
            out[0] = sine[(p >> 24) & 0x7fff];
            p = ((p + increment) & mask48) & ~(uint64_t(0xff8000) << 24);
            for(size_t k = 1; k < blockLength; ++k)
            {
                out[k] = sine[p >> 24];
                p = ((p + increment) & mask48) & ~(uint64_t(0xff8000) << 24);
            }
            hi = int32_t(p >> 24); lo = int32_t(p & 0xffffff);
        }
        // Two identical cascaded resonant high-pass sections; the feedback uses the limited values.
        static void cascade(const trxArith::Coefficients& c, int32_t& xn, int32_t& xo, int32_t& wn, int32_t& wo, int32_t& zn, int32_t& zo,
                            const std::array<int32_t, blockLength>& in, std::array<int32_t, blockLength>& z)
        {
            int32_t xm2 = xo, xm1 = xn, wm2 = wo, wm1 = wn, zm2 = zo, zm1 = zn;
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t w = trxArith::highPass(c, xm2, xm1, in[k], wm2, wm1);
                const int32_t y = trxArith::highPass(c, wm2, wm1, w, zm2, zm1);
                xm2 = xm1; xm1 = in[k]; wm2 = wm1; wm1 = w; zm2 = zm1; zm1 = y; z[k] = y;
            }
            xo = xm2; xn = xm1; wo = wm2; wn = wm1; zo = zm2; zn = zm1;
        }

        Raw m_controls{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };
}
