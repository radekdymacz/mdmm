#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxResonator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-CP (clap) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-CP (clap) machine review): integer words of 24 bits,
    // 56-bit accumulators in int64, a limiter after every accumulate. Per 32-sample block, forever and without a start
    // sequence (also while silent), it renders
    //   a tuned noise "room" component (the Fibonacci noise through an all-pole pair, scaled by ROOM),
    //   a second noise block gated by an exponentially decaying envelope that receives a burst at the start of each of four
    //   segments (the four hand claps; RATE sets the segment lengths), through two resonant high-pass stages and a tuned
    //   all-pole pair that reads the high-pass output two samples late,
    //   mixed as (clap + room) / 4, the room decaying by RSIZ per block.
    //
    // The machine reads no sampled data. The pitch-indexed resonator words are supplied through Tables
    // (engine/romTables/ or FNA's closed forms).
    //
    // All fourteen CPU words are written ONLY with a note (the original's writer returns without uploading otherwise), so a
    // parameter change reaches the voice at the next note: setControls stores the controls, latchNote() loads them.
    class TrxCpCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;      // CLPY TONE HARD RICH RATE ROOM RSIZ RTUN
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        struct Tables
        {
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return pitch.valid(); }
        };

        // The fourteen control words the CPU writes with a note (y1..ye), signed 24-bit.
        struct Raw
        {
            int32_t burst1 = 0;       // y1 amplitude of the first clap (consumed in its segment)
            int32_t burst2 = 0;       // y2 amplitude of the second clap; the trigger copies it to the third
            int32_t decay1 = 0;       // y3 envelope decay per sample, first segment; the trigger copies it to the others
            int32_t roomDecay = 0;    // y4 room decay per block
            int32_t pidxB = 0;        // y5 high-pass pitch index
            int32_t rowB = 0;         // y6 its Q row
            int32_t pidxC = 0;        // y7 all-pole (output) pitch index
            int32_t rowC = 0;         // y8 its Q row
            int32_t pidxA = 0;        // y9 room all-pole pitch index
            int32_t rowA = 0x40;      // ya its Q row
            int32_t room = 0;         // yb room level
            int32_t count1 = 0;       // yc first segment length in blocks
            int32_t count2 = 0;       // yd second
            int32_t count3 = 0;       // ye third
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init). The note words that the DSP
        // changes (the consumed bursts, the room level, the segment counters) live here; the others are in the latched record.
        struct State
        {
            int32_t burst1 = 0, burst2 = 0, room = 0, count1 = 0, count2 = 0, count3 = 0;   // y1, y2, yb, yc, yd, ye
            int32_t burst3 = 0, burst4 = 0, decay2 = 0, decay3 = 0, decay4 = 0;             // yf, y10, y11, y12, y13 (the trigger)
            int32_t env = 0;                                                                  // y14
            int32_t noiseA = 0x29a, noiseB = 1;                                               // y15, y16
            int32_t o1h1 = 0, o1h2 = 0, o2h1 = 0, o2h2 = 0, ih1 = 0, ih2 = 0;                 // y17..y1c high-pass histories
            int32_t cs2 = 0, cs1 = 0, ct1 = 0, ct2 = 0;                                       // y1d, y1e, y1f, y20 output all-pole
            int32_t as2 = 0, as1 = 0, at1 = 0, at2 = 0;                                       // y21, y22, y23, y24 room all-pole
            bool operator==(const State& o) const
            {
                return burst1 == o.burst1 && burst2 == o.burst2 && room == o.room && count1 == o.count1 && count2 == o.count2 && count3 == o.count3 &&
                       burst3 == o.burst3 && burst4 == o.burst4 && decay2 == o.decay2 && decay3 == o.decay3 && decay4 == o.decay4 && env == o.env &&
                       noiseA == o.noiseA && noiseB == o.noiseB && o1h1 == o.o1h1 && o1h2 == o.o1h2 && o2h1 == o.o2h1 && o2h2 == o.o2h2 &&
                       ih1 == o.ih1 && ih2 == o.ih2 && cs2 == o.cs2 && cs1 == o.cs1 && ct1 == o.ct1 && ct2 == o.ct2 &&
                       as2 == o.as2 && as1 == o.as1 && at1 == o.at1 && at2 == o.at2;
            }
        };
        static constexpr size_t stateWordCount = 36;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.burst1, r.burst2, r.decay1, r.roomDecay, r.room, r.count1, r.count2, r.count3})
                if(!validWord(w)) return false;
            return trxArith::pitchSupported(r.pidxA, r.rowA) && trxArith::pitchSupported(r.pidxB, r.rowB) && trxArith::pitchSupported(r.pidxC, r.rowC);
        }

        // ---- control laws (CPU writer, eight effective 14-bit words; nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const uint32_t v = w;
            switch(index)
            {
            case 0:     // CLPY: the amplitudes of the first two claps (the third follows the second)
            {
                const uint32_t m0 = v * 0x119u;
                raw.burst1 = int32_t(m0 + 0x399999u); raw.burst2 = int32_t((m0 >> 1) + 0x333333u);
                break;
            }
            case 1: raw.pidxC = int32_t((v >> 8) + 0x6a0); raw.pidxB = int32_t((v >> 5) + 0x2c0); break;       // TONE
            case 2: raw.rowB = raw.rowC = int32_t((v + 0x30) >> 8); break;                                      // HARD
            case 3: raw.decay1 = int32_t(trxArith::decayCoefficient((v >> 7) + 0x90)); break;                   // RICH
            case 4:                                                                                             // RATE
            {
                const uint32_t m1 = (v * 0xc01du) >> 16, m2 = (v * 0x7fd1u) >> 16;
                raw.count1 = int32_t(((((v - m1) & 0xffffu) >> 1) + m1) >> 9) + 1;
                raw.count2 = int32_t((v * 0x41abu) >> 23) + 1;
                raw.count3 = int32_t(((((v - m2) & 0xffffu) >> 1) + m2) >> 9) + 1;
                break;
            }
            case 5: raw.room = int32_t((v << 9) & 0xfffe00u); break;                                            // ROOM
            case 6: raw.roomDecay = int32_t(trxArith::decayCoefficient(((v >> 8) & 0xff) + 0x55)); break;       // RSIZ
            default: raw.pidxA = int32_t((v >> 5) + 0x400); raw.rowA = 0x40; break;                             // RTUN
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
        // FNA's defaults (not recovered): CLPY 80, TONE 64, HARD 40, RICH 48, RATE 48, ROOM 40, RSIZ 64, RTUN 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {80, 64, 40, 48, 48, 40, 64, 64}; }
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
        // The words the voice is currently playing (the controls of the last note).
        [[nodiscard]] const Raw& record() const { return m_record; }
        // Machine-change initialisation: the noise pair and the twelve filter histories. Nothing else.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.noiseA = 0x29a; s.noiseB = 1;
            s.o1h1 = s.o1h2 = s.o2h1 = s.o2h2 = s.ih1 = s.ih2 = 0;
            s.cs2 = s.cs1 = s.ct1 = s.ct2 = 0; s.as2 = s.as1 = s.at1 = s.at2 = 0;
            m_float = {};
            return true;
        }
        // The CPU's note upload: all fourteen words. The DSP-consumed words (the first two bursts, the room level, the three
        // segment counters) are loaded into the state.
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_record = m_controls;
            auto& s = m_state;
            s.burst1 = m_record.burst1; s.burst2 = m_record.burst2; s.room = m_record.room;
            s.count1 = m_record.count1; s.count2 = m_record.count2; s.count3 = m_record.count3;
            return true;
        }
        // Trigger: the envelope clears, the third burst copies the second, the fourth is 0.4, the decays of the last three segments
        // copy the first. The noise, the filters, the room and the counters are not touched (a retrigger rings through the filters).
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.env = 0; s.burst3 = s.burst2; s.burst4 = 0x333333;
            s.decay2 = s.decay3 = s.decay4 = m_record.decay1;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.burst1, s.burst2, s.room, s.count1, s.count2, s.count3, s.burst3, s.burst4, s.decay2, s.decay3, s.decay4, s.env, s.noiseA, s.noiseB,
                                   s.o1h1, s.o1h2, s.o2h1, s.o2h2, s.ih1, s.ih2, s.cs2, s.cs1, s.ct1, s.ct2, s.as2, s.as1, s.at1, s.at2})
                if(!validWord(w)) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared, when the tables are
        // incomplete or when a resonator index leaves the supported domain.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            const Raw& r = m_record;
            Coefficients ca, cb, cc;
            if(!coefficients(tables.pitch, r.pidxA, r.rowA, ca) || !coefficients(tables.pitch, r.pidxB, r.rowB, cb) ||
               !coefficients(tables.pitch, r.pidxC, r.rowC, cc)) return false;
            auto& s = m_state;
            std::array<int32_t, blockLength> noise1{}, noise2{}, tA{}, gated{}, stage1{}, stage2{}, feed{}, tC{};

            // 1. first noise block through the room resonator
            fibonacci(noise1);
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t a = allPole(ca, s.as2, s.as1, noise1[i]); s.as2 = s.as1; s.as1 = a;
                const int32_t b = allPole(ca, s.at2, s.at1, a); s.at2 = s.at1; s.at1 = b;
                tA[i] = b;
            }
            // 2. second noise block, gated by the four-segment envelope
            fibonacci(noise2);
            {
                int64_t b = up24(s.env);
                int32_t decay;
                if(s.count1 != 0) { s.count1 = lim(up24(int64_t(s.count1) - 1)); b += up24(s.burst1); s.burst1 = 0; decay = r.decay1; }
                else if(s.count2 != 0) { s.count2 = lim(up24(int64_t(s.count2) - 1)); b += up24(s.burst2); s.burst2 = 0; decay = s.decay2; }
                else if(s.count3 != 0) { s.count3 = lim(up24(int64_t(s.count3) - 1)); b += up24(s.burst3); s.burst3 = 0; decay = s.decay3; }
                else { b += up24(s.burst4); s.burst4 = 0; decay = s.decay4; }
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t level = lim(b);
                    gated[i] = lim(mpy(level, noise2[i]));
                    b = mpy(decay, level);
                }
                s.env = lim(b);
            }
            // 3. two resonant high-pass stages; the second reads the first stage's history from before this block as its input history
            const int32_t earlier2 = s.o2h2, earlier1 = s.o2h1;       // the output history before the block: the first two inputs of the all-pole pair
            {
                int32_t x2 = s.o1h2, x1 = s.o1h1;                      // stage 2's input history = stage 1's output history before the block
                int32_t a2 = s.ih2, a1 = s.ih1, y2 = s.o1h2, y1 = s.o1h1;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t y = highPass(cb, a2, a1, gated[i], y2, y1);
                    a2 = a1; a1 = gated[i]; y2 = y1; y1 = y; stage1[i] = y;
                }
                s.ih2 = a2; s.ih1 = a1; s.o1h2 = y2; s.o1h1 = y1;
                int32_t z2 = s.o2h2, z1 = s.o2h1;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t y = highPass(cb, x2, x1, stage1[i], z2, z1);
                    x2 = x1; x1 = stage1[i]; z2 = z1; z1 = y; stage2[i] = y;
                }
                s.o2h2 = z2; s.o2h1 = z1;
            }
            // 4. the all-pole pair on the high-pass output delayed by two samples
            feed[0] = earlier2; feed[1] = earlier1;
            for(size_t i = 2; i < blockLength; ++i) feed[i] = stage2[i - 2];
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t a = allPole(cc, s.cs2, s.cs1, feed[i]); s.cs2 = s.cs1; s.cs1 = a;
                const int32_t b = allPole(cc, s.ct2, s.ct1, a); s.ct2 = s.ct1; s.ct1 = b;
                tC[i] = b;
            }
            // 5. mix; the room decays by RSIZ per block
            const int32_t room = s.room;
            s.room = lim(mpy(s.room, r.roomDecay));
            for(size_t i = 0; i < blockLength; ++i) output[i] = lim((up24(tC[i]) + mpy(room, tA[i])) >> 2);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (noise generators, the four-segment envelope, counters, coefficient words) as
        // processWords, the nine filter sections in float in one sample loop (fnaTrxFloat.h); Exact renders processWords, the oracle.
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
            const Raw& r = m_record;
            trxArith::Coefficients ka, kb, kc;
            if(!trxArith::coefficients(tables.pitch, r.pidxA, r.rowA, ka) || !trxArith::coefficients(tables.pitch, r.pidxB, r.rowB, kb) ||
               !trxArith::coefficients(tables.pitch, r.pidxC, r.rowC, kc)) return false;
            auto& s = m_state;
            std::array<int32_t, blockLength> noise1{}, noise2{};
            Vec n1, gated;
            fibonacci(noise1);
            fibonacci(noise2);
            for(size_t i = 0; i < blockLength; ++i) n1[i] = wordD(noise1[i]);
            // the four-segment envelope gates the second noise block (integer, exact)
            {
                int64_t b = up24(s.env);
                int32_t decay;
                if(s.count1 != 0) { s.count1 = lim(up24(int64_t(s.count1) - 1)); b += up24(s.burst1); s.burst1 = 0; decay = r.decay1; }
                else if(s.count2 != 0) { s.count2 = lim(up24(int64_t(s.count2) - 1)); b += up24(s.burst2); s.burst2 = 0; decay = s.decay2; }
                else if(s.count3 != 0) { s.count3 = lim(up24(int64_t(s.count3) - 1)); b += up24(s.burst3); s.burst3 = 0; decay = s.decay3; }
                else { b += up24(s.burst4); s.burst4 = 0; decay = s.decay4; }
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t level = lim(b);
                    gated[i] = wordD(level) * wordD(noise2[i]);
                    b = mpy(decay, level);
                }
                s.env = lim(b);
            }
            const double room = wordD(s.room);
            s.room = lim(mpy(s.room, r.roomDecay));
            const Cf fa(ka), fb(kb), fc(kc);
            Vec out;
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto limit, Peak& pk) {
                constexpr bool L = decltype(limit)::value;
                FloatState f = m_float;
                double e2 = f.h2.y2, e1 = f.h2.y1;     // the second high-pass's history before the block: the first two inputs of the output all-pole pair
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const double tA = f.a2.step<L>(fa, f.a1.step<L>(fa, n1[i], pk), pk);
                    const double h2 = f.h2.step<L>(fb, f.h1.step<L>(fb, gated[i], pk), pk);
                    const double feed = e2; e2 = e1; e1 = h2;
                    const double tC = f.c2.step<L>(fc, f.c1.step<L>(fc, feed, pk), pk);
                    out[i] = (tC + room * tA) * 0.25;
                }
                m_float = f;
            });
            m_float.flush();
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(mdvoice::satD(out[i])) * kOutputLevel;
            return true;
        }

    private:
        struct FloatState
        {
            trxfloat::Ap a1, a2, c1, c2;
            trxfloat::Hp h1, h2;
            void flush() { a1.flush(); a2.flush(); c1.flush(); c2.flush(); h1.flush(); h2.flush(); }
        };
        // 32 Fibonacci words modulo 2^24; the pair advances by 32 steps.
        void fibonacci(std::array<int32_t, blockLength>& out)
        {
            int32_t b = m_state.noiseA, x1 = m_state.noiseB;
            for(size_t k = 0; k < blockLength - 1; ++k) { b = trxArith::wrap24(int64_t(b) + x1); const int32_t x0 = x1; out[k] = b; x1 = b; b = x0; }
            b = trxArith::wrap24(int64_t(b) + x1);
            m_state.noiseA = x1; m_state.noiseB = b; out[blockLength - 1] = b;
        }

        Raw m_controls{}, m_record{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    // FNA's default TRX-CP controls: the default knobs through the control laws.
    inline TrxCpCandidate::Raw defaultTrxCpControls() { return TrxCpCandidate::defaultControls(); }
}
