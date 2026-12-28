#pragma once

#include "fnaTrxFloat.h"
#include "fnaTrxHatTables.h"
#include "fnaTrxResonator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-CY (cymbal) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-CY (cymbal) machine review): integer words of 24 bits, 56-bit
    // accumulators in int64, a limiter after every accumulate. Per 32-sample block, forever and without a start sequence (also while
    // silent), it renders
    //   the six square-wave oscillators of the hi-hats (periods 114, 102, 86, 80, 58, 52) mixed with six gains,
    //   two parallel paths, each a two-stage resonant high-pass, a delay of two samples and a two-stage unity-DC resonator,
    //   each path scaled by its own level (a block-constant level that decays geometrically per block),
    //   mixed as (A * TOP + B * 0.5) / 2.
    //
    // The windows and the pitch-indexed resonator words are supplied through Tables (engine/romTables/ or FNA's closed forms).
    // No allocation, no locks.
    //
    // Quirks kept on purpose (bit-exact mode): the machine-change init does not clear the path levels or the latched Q rows, so the
    // first note after a change of machine starts from whatever those words held; the Q row of the path-A high-pass is read live
    // (PEAK acts at once on it, but at the next note on the other three filters); a retrigger ADDS 0.631 to both levels.
    class TrxCyCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 6;      // RICH DEC TOP TTUN SIZE PEAK
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        struct Tables
        {
            const int32_t* windows = nullptr;
            trxArith::PitchView pitch;
            [[nodiscard]] bool valid() const { return windows && pitch.valid(); }
        };

        // The thirteen control words the CPU writes on every upload (y1..yd), signed 24-bit.
        struct Raw
        {
            int32_t decayB = 0;                  // y1 path-B level factor per block
            std::array<int32_t, 6> gains{};      // y2..y7 gains of the six square waves
            int32_t pidxA2 = 0;                  // y8 path-A resonator pitch index
            int32_t pidxB1 = 0;                  // y9 path-B high-pass pitch index
            int32_t pidxB2 = 0;                  // ya path-B resonator pitch index
            int32_t gainA = 0;                   // yb path-A output gain
            int32_t row = 0;                     // yc Q row (PEAK)
            int32_t decayA = 0;                  // yd path-A level factor per block
            bool operator==(const Raw& o) const
            {
                return decayB == o.decayB && gains == o.gains && pidxA2 == o.pidxA2 && pidxB1 == o.pidxB1 && pidxB2 == o.pidxB2 && gainA == o.gainA && row == o.row && decayA == o.decayA;
            }
        };

        // The per-voice DSP state, signed 24-bit words (initial values: the machine-change init).
        struct State
        {
            int32_t rowA2 = 0, rowB1 = 0, rowB2 = 0;     // ye, yf, y10 Q rows latched from PEAK at the trigger
            int32_t pidxA1 = 0x680;                      // y11 path-A high-pass pitch index (a constant of the init)
            int32_t gainB = 0x400000;                    // y12 path-B output gain (a constant of the init)
            int32_t levelA = 0, levelB = 0;              // y13, y14 path levels
            std::array<int32_t, 6> offset{};             // y15..y1a window read offsets
            // per path: high-pass stage 1 out (newer, older), stage 2 out (newer, older), input (newer, older); resonator stage 1 out (older, newer), stage 2 out (newer, older)
            std::array<int32_t, 6> hpA{}, hpB{};         // y1b..y20, y25..y2a
            std::array<int32_t, 4> apA{}, apB{};         // y21..y24, y2b..y2e
            bool operator==(const State& o) const
            {
                return rowA2 == o.rowA2 && rowB1 == o.rowB1 && rowB2 == o.rowB2 && pidxA1 == o.pidxA1 && gainB == o.gainB && levelA == o.levelA && levelB == o.levelB &&
                       offset == o.offset && hpA == o.hpA && hpB == o.hpB && apA == o.apA && apB == o.apB;
            }
        };
        static constexpr size_t stateWordCount = 33;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            for(const int32_t w : {r.decayB, r.gainA, r.decayA}) if(!validWord(w)) return false;
            for(const int32_t w : r.gains) if(!validWord(w)) return false;
            return trxArith::pitchSupported(r.pidxA2, r.row) && trxArith::pitchSupported(r.pidxB1, r.row) && trxArith::pitchSupported(r.pidxB2, r.row);
        }

        // ---- control laws (CPU writer, six effective 14-bit words; nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, size_t index, uint32_t w)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0:     // RICH: the six square-wave gains, piecewise in the word
            {
                const auto q = [](int64_t x) { return int64_t((((x >> 2) & 0xffff) * 0x4925) >> 17); };
                const int64_t f = 0x800 - (v >> 3);
                int64_t c[6];
                c[0] = v <= 0x1fff ? v >> 5 : 0x200 - (v >> 5);
                c[1] = v <= 0x2a2f ? q(v) - 0x7b : 0x200 - (((((v >> 1) & 0xffff) * 0xc30d)) >> 20);
                c[2] = v <= 0x3461 ? q(v) - 0xd7 : 0x1b9 - ((v * 0xe071) >> 22);
                c[3] = (v >> 5) - 0x100;
                c[4] = v <= 0x8bf ? -0xe6 - ((v * 0xbc53) >> 22) : ((v * 0x469f) >> 19) - 0x14d;
                const int64_t t = (v * 0x5c99) >> 16;
                c[5] = v <= 0x12f1 ? -0x9a - ((t + (((v - t) & 0xffff) >> 1)) >> 5) : q(v) - 0x1ac;
                for(size_t k = 0; k < 6; ++k) raw.gains[k] = trxArith::wrap24(c[k] * f + 0x63fbc);
                break;
            }
            case 1: raw.decayA = int32_t(2 * v + 0x7f263b); raw.decayB = int32_t(2 * v + 0x7f67fd); break;      // DEC
            case 2: raw.gainA = int32_t(v * 0x180 + 0x200000); break;                                           // TOP
            case 3: raw.pidxA2 = int32_t((v >> 6) + 0x600); break;                                              // TTUN
            case 4: raw.pidxB1 = int32_t((v >> 6) + 0x400); raw.pidxB2 = int32_t((v >> 6) + 0x600); break;      // SIZE
            default: raw.row = int32_t(((v * 0xaaab) >> 24) + 0x20); break;                                     // PEAK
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
        // FNA's defaults (not recovered): RICH 64, DEC 64, TOP 64, TTUN 64, SIZE 64, PEAK 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64, 64, 64}; }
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
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the path-A high-pass index and the path-B gain constants, the window offsets and the 20 filter words.
        // The path levels and the latched Q rows are NOT cleared (see the class comment).
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.pidxA1 = 0x680; s.gainB = 0x400000;
            s.offset.fill(0); s.hpA.fill(0); s.hpB.fill(0); s.apA.fill(0); s.apB.fill(0);
            m_float = {};
            return true;
        }
        // Every control word is written on every upload: there are no note-only words.
        bool latchNote() { return m_prepared; }
        // Trigger: both levels ADD 0.631 (saturating), the three latched Q rows take the current PEAK row. The filters and the offsets are kept.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.levelA = trxArith::lim(trxArith::up24(int64_t(0x50c335) + s.levelA));
            s.levelB = trxArith::lim(trxArith::up24(int64_t(0x50c335) + s.levelB));
            s.rowA2 = s.rowB1 = s.rowB2 = m_controls.row;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits, window offsets outside their period and unsupported pitch indices or rows.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.rowA2, s.rowB1, s.rowB2, s.pidxA1, s.gainB, s.levelA, s.levelB}) if(!validWord(w)) return false;
            for(const auto* group : {&s.hpA, &s.hpB}) for(const int32_t w : *group) if(!validWord(w)) return false;
            for(const auto* group : {&s.apA, &s.apB}) for(const int32_t w : *group) if(!validWord(w)) return false;
            for(size_t k = 0; k < TrxHatFnaTables::windowCount; ++k)
                if(s.offset[k] < 0 || size_t(s.offset[k]) >= TrxHatFnaTables::period[k]) return false;
            if(!trxArith::pitchSupported(s.pidxA1, 0) || s.rowA2 < 0 || s.rowA2 > 127 || s.rowB1 < 0 || s.rowB1 > 127 || s.rowB2 < 0 || s.rowB2 > 127) return false;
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
            Coefficients ha, aa, hb, ab;
            if(!coefficients(tables.pitch, s.pidxA1, c.row, ha) || !coefficients(tables.pitch, c.pidxA2, s.rowA2, aa) ||
               !coefficients(tables.pitch, c.pidxB1, s.rowB1, hb) || !coefficients(tables.pitch, c.pidxB2, s.rowB2, ab)) return false;
            std::array<int32_t, blockLength> x{}, pathA{}, pathB{};
            // 1. the six windows
            for(size_t k = 0; k < TrxHatFnaTables::windowCount; ++k)
            {
                const int32_t* window = tables.windows + TrxHatFnaTables::base[k];
                const int32_t period = int32_t(TrxHatFnaTables::period[k]);
                int32_t pos = s.offset[k];
                for(size_t i = 0; i < blockLength; ++i)
                {
                    x[i] = lim(mpy(window[pos], c.gains[k]) + up24(x[i]));
                    if(++pos == period) pos = 0;
                }
                s.offset[k] = pos;
            }
            path(ha, aa, s.hpA, s.apA, x, pathA);
            path(hb, ab, s.hpB, s.apB, x, pathB);
            // 2. block-constant levels (the old level scales this block), then the geometric decay
            const int32_t la = s.levelA, lb = s.levelB;
            for(size_t i = 0; i < blockLength; ++i) { pathA[i] = lim(mpy(pathA[i], la)); pathB[i] = lim(mpy(pathB[i], lb)); }
            s.levelA = lim(mpy(c.decayA, la)); s.levelB = lim(mpy(c.decayB, lb));
            // 3. output
            for(size_t i = 0; i < blockLength; ++i) output[i] = lim((mpy(pathA[i], c.gainA) + mpy(pathB[i], s.gainB)) >> 1);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (levels, window offsets, coefficient words) as processWords, the windows
        // and the filter sections in float (fnaTrxFloat.h); Exact renders processWords, the oracle.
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
            const Raw& c = m_controls;
            auto& s = m_state;
            trxArith::Coefficients ha, aa, hb, ab;
            if(!trxArith::coefficients(tables.pitch, s.pidxA1, c.row, ha) || !trxArith::coefficients(tables.pitch, c.pidxA2, s.rowA2, aa) ||
               !trxArith::coefficients(tables.pitch, c.pidxB1, s.rowB1, hb) || !trxArith::coefficients(tables.pitch, c.pidxB2, s.rowB2, ab)) return false;
            // 1. the six windows
            Vec x{};
            windowSum(tables.windows, c.gains, s.offset, x);
            // 2. the two paths
            const Cf cha(ha), caa(aa), chb(hb), cab(ab);
            Vec pa{}, pb{};
            trxfloat::limitedOrNot(m_float, m_hot, [&](auto lim, Peak& pk) {
                constexpr bool L = decltype(lim)::value;
                floatPaths<L>(cha, caa, chb, cab, m_float, x, pa, pb, pk);
            });
            m_float.a.flush(); m_float.b.flush();
            // 3. block-constant levels (the old level scales this block), then the geometric decay; the output
            const double la = wordD(s.levelA), lb = wordD(s.levelB), gA = wordD(c.gainA), gB = wordD(s.gainB);
            s.levelA = trxArith::lim(trxArith::mpy(c.decayA, s.levelA)); s.levelB = trxArith::lim(trxArith::mpy(c.decayB, s.levelB));
            const double fa = la * gA * 0.5, fb = lb * gB * 0.5;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(mdvoice::satD(pa[i] * fa + pb[i] * fb)) * kOutputLevel;
            return true;
        }

    private:
        struct FloatPath { trxfloat::Hp h1, h2; trxfloat::Ap r1, r2; void flush() { h1.flush(); h2.flush(); r1.flush(); r2.flush(); } };
        struct FloatState { FloatPath a, b; };
        // Both paths in one sample loop: high-pass x2, a delay of two samples (a two-register shift), all-pole x2.
        template<bool L> static void floatPaths(const trxfloat::Cf& hA, const trxfloat::Cf& rA, const trxfloat::Cf& hB, const trxfloat::Cf& rB, FloatState& st,
                                                const trxfloat::Vec& x, trxfloat::Vec& outA, trxfloat::Vec& outB, trxfloat::Peak& pk)
        {
            FloatPath a = st.a, b = st.b;
            double ea2 = a.h2.y2, ea1 = a.h2.y1, eb2 = b.h2.y2, eb1 = b.h2.y1;     // the stage-2 histories before the block: the first two inputs of the resonators
            for(size_t k = 0; k < trxfloat::blockLength; ++k)
            {
                const double in = x[k];
                const double a2 = a.h2.step<L>(hA, a.h1.step<L>(hA, in, pk), pk);
                const double b2 = b.h2.step<L>(hB, b.h1.step<L>(hB, in, pk), pk);
                const double fa = ea2, fb = eb2;
                ea2 = ea1; ea1 = a2; eb2 = eb1; eb1 = b2;
                outA[k] = a.r2.step<L>(rA, a.r1.step<L>(rA, fa, pk), pk);
                outB[k] = b.r2.step<L>(rB, b.r1.step<L>(rB, fb, pk), pk);
            }
            st.a = a; st.b = b;
        }

        // One path: hp = {a1, a2 (stage 1 out newer, older), b1, b2 (stage 2), x1, x2 (input)}, ap = {s2, s1 (stage 1 older, newer), t1, t2 (stage 2 newer, older)}.
        static void path(const trxArith::Coefficients& high, const trxArith::Coefficients& pole, std::array<int32_t, 6>& hp, std::array<int32_t, 4>& ap,
                         const std::array<int32_t, blockLength>& in, std::array<int32_t, blockLength>& out)
        {
            using namespace trxArith;
            int32_t a1 = hp[0], a2 = hp[1], b1 = hp[2], b2 = hp[3], x1 = hp[4], x2 = hp[5];
            const int32_t delayed2 = b2, delayed1 = b1;       // the stage-2 history before the block: the first two inputs of the resonator
            std::array<int32_t, blockLength> filtered{};
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t ya = highPass(high, x2, x1, in[k], a2, a1);
                const int32_t yb = highPass(high, a2, a1, ya, b2, b1);
                a2 = a1; a1 = ya; b2 = b1; b1 = yb; x2 = x1; x1 = in[k]; filtered[k] = yb;
            }
            hp = {a1, a2, b1, b2, x1, x2};
            int32_t s2 = ap[0], s1 = ap[1], t1 = ap[2], t2 = ap[3];
            for(size_t k = 0; k < blockLength; ++k)
            {
                const int32_t d = k == 0 ? delayed2 : k == 1 ? delayed1 : filtered[k - 2];
                const int32_t s = allPole(pole, s2, s1, d); s2 = s1; s1 = s;
                const int32_t t = allPole(pole, t2, t1, s); t2 = t1; t1 = t;
                out[k] = t;
            }
            ap = {s2, s1, t1, t2};
        }

        Raw m_controls{};
        State m_state{};
        FloatState m_float{};
        bool m_hot = false;     // the last block reached full scale (fnaTrxFloat.h limitedOrNot)
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    inline TrxCyCandidate::Raw defaultTrxCyControls() { return TrxCyCandidate::defaultControls(); }
}
