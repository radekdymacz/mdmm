#pragma once

#include "fnaE12Core.h"
#include "fnaE12HighPass.h"
#include "fnaE12Writer.h"
#include "fnaMdVoiceFloat.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent source of the pair machines of the E12 family (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "Pair machines: E12-SD, E12-RS, E12-RC"): a 12-bit machine that plays TWO
    // factory samples at one read position and one pitch and mixes them with the fourth knob. The render is the shared E12 playback core (fnaE12Core.h,
    // signed phase, plain envelope, the kick's retrigger tail) and, per 32-sample block and forever (also after the samples have ended):
    //   base ring     the 68 packed words of the base sample unpacked into the ring (as every E12 machine),
    //   second ring   while the position is inside the second sample (the base position < the second sample's length): the same unpack of the second sample,
    //   mix           x[j] = limit(2 x[j] P + 2 y[j] Q) over the 136 ring samples, P = the record word y:$0b (the fourth knob's level), and
    //                   E12-SD, E12-RC  Q = limit(S - P), S = full scale while the second sample is inside, else P (so Q = 0: the base sample alone, scaled by P),
    //                   E12-RS          Q = full scale while the second sample is inside, else 0 (the second sample at unity, the base sample at level P),
    //   gain          env_0 = the envelope word, env_{k+1} = 2 env_k DEC (the envelope also bends the pitch through BEND), v_k = limit(2 fir_k env_k),
    //   high-pass     the resonant second-order high-pass of the single-sample machines with its feed-forward gain fixed at one half.
    // No allocation, no locks. The record is the original's voice record (35 words, the type of E12-BD's and the single-sample machines') plus the two
    // words that only the pair machines have: the second sample's start address and length (y:$24 and y:$23). E12-BR, E12-SH and E12-BC are the same render with other samples
    // (E12FnaTables::pairSamples) and, for SH, its own writer; BR and BC use the SD writer.
    //
    // Quirks kept on purpose (all proven against the original, docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)): the voice never stops; a machine change (init) clears only the four filter
    // words y17..y1a (not the descriptor index, not y1b) and a trigger reads the machine's two fixed descriptors, restarts position, timer, count and
    // envelope (to full scale) and latches the start offset and the repeat count but does NOT reset the filter; the base sample is scaled by P even where
    // the second sample is not playing (P = 0 is silence there); the second sample is shorter than the base in every pair machine, so after it ended the
    // output is the base sample scaled by P.
    class E12PairCandidate
    {
    public:
        static constexpr size_t blockLength = e12play::blockLength;
        static constexpr size_t knobCount = e12writer::knobCount;   // PTCH DEC HP (RING | RATL | BELL) STRT RTRG RTIM BEND
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = e12writer::EffectiveWords;
        using KnobWords = e12writer::KnobWords;
        using Record = e12play::Record;
        using Tables = E12FnaTables::View;
        using Raw = e12writer::Raw;
        using Controls = e12writer::Controls;
        using Filter = e12play::FilterWords;

        // The record word that every pair writer fills with its y11, the base sample's level P.
        static constexpr size_t levelWord = 0x0b;

        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validRaw(const Raw& r) { return e12writer::validRaw(r); }
        static bool validControls(const Controls& c) { return e12writer::validControls(c); }

        // ---- control laws ----
        // The CPU writer of a pair machine turns eight effective 14-bit words w0..w7 into the eleven control words y1..y11 of the record. The laws shared by
        // every E12 writer are in fnaE12Writer.h (y1 PTCH, y3 DEC, y8 BEND, y9 RTRG, y10 RTIM); the pair ones:
        //   E12-SD (writer $202ae8):  y1 = PTCH law, y4 = 0 (the filter index is fixed), y5 = clamp(((w0 * 0xcccd) >> 21) + (w2 >> 3) + 0x32, 0, 0x7ff),
        //                             y6 = (w4 << 7) & 0x7fff80, y7 = 0x7fffff, y11 = (w3 << 9) & 0x1fffe00 (24-bit masked: 0 .. 0x7ffe00)
        //   E12-RS (writer $20325e):  as SD, but y11 = TB[w3 >> 7] << 6 with the 128-word CPU table TB (the ratio table of the tables)
        //   E12-RC (writer $202cb8):  d2 = tdiv(5 w0 - 0xa000, 6) + 0x2000, y1 = PT[(d2 >> 5) & 127] << ((d2 >> 12) + 8) (the pitch law of OH, CC and TR),
        //                             y5 = clamp((w2 >> 3) + 0x32 + tdiv(d2, 0x28), 0, 0x7ff), the other words as SD
        //   E12-BR, E12-BC (writer $202ae8): the same routine as SD, unchanged
        //   E12-SH (writer $20308c):  d = w0 >> 6, y1 = PT[d & 127] << ((d >> 7) + 9) (one octave below SD's, half the knob resolution),
        //                             y5 = clamp((w2 >> 3) + ((w0 * 0xcccd) >> 22) + 0x98, 0, 0x7ff), the other words as SD
        static constexpr bool hasWriter(const E12Kind kind)
        {
            return kind == E12Kind::Sd || kind == E12Kind::Rs || kind == E12Kind::Rc || kind == E12Kind::Br || kind == E12Kind::Sh || kind == E12Kind::Bc;
        }
        // E12-RS's writer reads a table of the table source; any other pair writer does not (a null `tables` is accepted for them).
        static bool fromEffectiveWords(const E12Kind kind, const EffectiveWords& w, const Tables& tables, Raw& out)
        {
            if(!hasWriter(kind)) return false;
            if(kind == E12Kind::Rs && !tables.ratioValid()) return false;
            for(const auto word : w) if(word > 16383) return false;
            Raw r;
            auto& y = r.y;
            if(kind == E12Kind::Rc)
            {
                const int64_t d2 = (5 * int64_t(w[0]) - 0xa000) / 6 + 0x2000;   // C++ division truncates toward zero, as the 68k's
                y[1] = e12writer::pt(d2 >> 5) << ((d2 >> 12) + 8);
                y[5] = std::clamp<int64_t>((int64_t(w[2]) >> 3) + 0x32 + d2 / 0x28, 0, 0x7ff);
            }
            else if(kind == E12Kind::Sh)
            {
                const int64_t d = int64_t(w[0]) >> 6;
                y[1] = e12writer::pt(d) << ((d >> 7) + 9);
                y[5] = std::clamp<int64_t>((int64_t(w[2]) >> 3) + ((int64_t(w[0]) * 0xcccd) >> 22) + 0x98, 0, 0x7ff);
            }
            else
            {
                y[1] = e12writer::pitchWord(w[0]);
                y[5] = std::clamp<int64_t>(((int64_t(w[0]) * 0xcccd) >> 21) + (int64_t(w[2]) >> 3) + 0x32, 0, 0x7ff);
            }
            y[2] = 0;
            y[3] = e12writer::decayWord(w[1]);
            y[4] = 0;
            y[6] = (int64_t(w[4]) << 7) & 0x7fff80;
            y[7] = 0x7fffff;
            y[8] = e12writer::bendWord(w[7]);
            y[9] = e12writer::repeatWord(w[5]);
            y[10] = e12writer::intervalWord(w[6]);
            y[11] = kind == E12Kind::Rs ? (int64_t(tables.rsRatio[w[3] >> 7]) << 6) & 0xffffff : (int64_t(w[3]) << 9) & 0x1fffe00;
            r.hasY11 = true;
            e12writer::finish(r);
            out = r;
            return true;
        }
        static bool fromKnobWords(const E12Kind kind, const KnobWords& words, const Tables& tables, Controls& out)
        {
            Controls next;
            next.words = words;
            EffectiveWords w{};
            for(size_t i = 0; i < knobCount; ++i) w[i] = words[i];
            if(!fromEffectiveWords(kind, w, tables, next.raw)) return false;
            out = next;
            return true;
        }
        // One knob moved (index 0..7: PTCH DEC HP (RING | RATL | BELL) STRT RTRG RTIM BEND): the other words are kept; every control word is recomputed.
        static bool setWord(const E12Kind kind, const Tables& tables, Controls& c, size_t index, uint32_t word)
        {
            if(index >= knobCount || word > 16383) return false;
            KnobWords next = c.words;
            next[index] = uint16_t(word);
            return fromKnobWords(kind, next, tables, c);
        }
        static bool validKnob(double knob) { return e12writer::validKnob(knob); }
        static bool fromKnobs(const E12Kind kind, const std::array<double, knobCount>& knobs, const Tables& tables, Controls& out)
        {
            KnobWords words{};
            for(size_t i = 0; i < knobCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            return fromKnobWords(kind, words, tables, out);
        }
        // FNA's defaults (not recovered): PTCH 64 (native pitch), DEC 96, HP 0 (lowest cut-off), the level knob 64 (the middle: SD and RC blend the two samples
        // equally), STRT 0, RTRG 0, RTIM 0, BEND 64 (no bend).
        static constexpr std::array<double, knobCount> defaultKnobs() { return {64, 96, 0, 64, 0, 0, 0, 64}; }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_record = {};
            m_secondStart = m_secondLength = 0;
            m_notes = {};
            m_highPass.clear();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Writes the eleven control words into the record (a note or a parameter change). The other record words are untouched.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validRaw(raw)) return false;
            for(size_t i = 1; i <= 9; ++i) m_record[i] = raw.y[i];
            m_record[e12play::at::interval] = raw.y[10];
            m_record[levelWord] = raw.y[11];
            return true;
        }
        [[nodiscard]] Raw controls() const
        {
            Raw raw;
            for(size_t i = 1; i <= 9; ++i) raw.y[i] = m_record[i];
            raw.y[10] = m_record[e12play::at::interval];
            raw.y[11] = m_record[levelWord];
            raw.hasY11 = true;
            return raw;
        }
        // Machine-change initialisation: the four filter words y17..y1a are cleared; nothing else (the low word of the filter output, position, envelope and
        // retrigger words keep their values until the first trigger).
        bool init()
        {
            if(!m_prepared) return false;
            for(size_t i = Filter::outputSecond; i <= Filter::inputSecond; ++i) m_record[i] = 0;
            m_highPass.clear();
            return true;
        }
        // Trigger (a note): reads the descriptors of the machine's two samples; restarts position, timer and counter, the envelope to full scale,
        // latches both samples, the start offset (length x STRT of the base sample) and the repeat count. The filter state is kept. Refused (record
        // untouched) when the kind is not a pair machine or the table source does not provide a sample.
        bool trigger(const E12Kind kind, const Tables& tables)
        {
            using namespace e12play;
            const auto pair = E12FnaTables::pairSamples(kind);
            if(!m_prepared || !tables.valid() || pair.base >= E12FnaTables::sampleKinds || pair.second >= E12FnaTables::sampleKinds ||
               !tables.samples[pair.base].words || !tables.samples[pair.second].words) return false;
            auto& r = m_record;
            const int32_t* base = tables.descriptors + 3 * pair.base;
            const int32_t* second = tables.descriptors + 3 * pair.second;
            r[at::timerCount] = 0; r[at::timer] = 0; r[at::positionFrac] = 0;
            r[at::envelope] = 0x7fffff;
            m_secondStart = second[0]; m_secondLength = second[1];
            r[at::sampleStart] = base[0]; r[at::sampleLength] = base[1];
            r[at::positionInt] = trxArith::lim(trxArith::mpy(r[at::sampleLength], r[at::start]));
            r[at::repeatCount] = r[at::repeat];
            return true;
        }
        [[nodiscard]] const Record& record() const { return m_record; }
        [[nodiscard]] int32_t secondStart() const { return m_secondStart; }
        [[nodiscard]] int32_t secondLength() const { return m_secondLength; }
        // Testing/continuation seam: any record of 24-bit words and the two pair words.
        bool setRecord(const Record& rec, const int32_t secondStart, const int32_t secondLength)
        {
            if(!m_prepared || !validWord(secondStart) || !validWord(secondLength)) return false;
            for(const int32_t w : rec) if(!validWord(w)) return false;
            m_record = rec;
            m_secondStart = secondStart;
            m_secondLength = secondLength;
            return true;
        }
        [[nodiscard]] const e12play::BlockNotes& notes() const { return m_notes; }

        // Renders the next 32 output words of the machine `kind` (its mix rule). Returns false (record and output untouched) when unprepared, the kind is
        // not a pair machine or the tables are incomplete.
        bool processWords(const E12Kind kind, const Tables& tables, WordBlock& output)
        {
            using namespace e12play;
            using namespace trxArith;
            if(!m_prepared || !hasWriter(kind) || !tables.valid() || !tables.filterValid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            setLimit(r);
            layout<PairRule>(r, step<PairRule>(r), s, m_notes);
            unpack(r, tables, s, m_notes);

            // the second sample plays while the base position is inside its length (signed compare); the mix scales the base ring by P and adds the second
            // ring by Q (Q = 0 when the second sample is not playing, so its ring is not read)
            const bool inside = s.base < m_secondLength;
            std::array<int32_t, ringLength> second{};
            if(inside) unpackAt(m_secondStart, s.base, tables, second, m_notes);
            const int32_t level = r[levelWord];
            const int32_t secondLevel = kind == E12Kind::Rs ? (inside ? maximumWord : 0)
                : std::clamp<int32_t>((inside ? maximumWord : level) - level, minimumWord, maximumWord);
            for(size_t j = 0; j < ringLength; ++j) s.ring[j] = lim(mpy(s.ring[j], level) + mpy(second[j], secondLevel));

            // the envelope decays by DEC per sample; each output is its sample times the envelope at that sample
            std::array<int32_t, blockLength> gained{};
            int32_t env = r[at::envelope];
            for(size_t k = 0; k < blockLength; ++k)
            {
                gained[k] = lim(mpy(fir(s, tables, k, m_notes), env));
                env = lim(mpy(env, r[at::gainCoefficient]));
            }
            r[at::envelope] = env;
            highPassRun(r, pairHighPassCoefficients(tables, r[Filter::qIndex], r[Filter::cutoffIndex], m_notes.outsideFilter), gained, output);
            return true;
        }
        // Float output: word / 2^23. Same as processWords.
        // The product path (mdvoice::VoicePath::Float, the default): the control path as integers, the audio in float (fnaE12Core.h, "The float render";
        // the high-pass in double). processWords stays the oracle. Output level: kOutputLevel x the original's word scale.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }
        static constexpr float kOutputLevel = 1.0f;
        bool processBlock(const E12Kind kind, const Tables& tables, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(kind, tables, output);
            WordBlock words{};
            if(!processWords(kind, tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }
        bool processFloat(const E12Kind kind, const Tables& tables, Block& output)
        {
            using namespace e12play;
            using namespace trxArith;
            if(!m_prepared || !hasWriter(kind) || !tables.valid() || !tables.filterValid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            setLimit(r);
            layout<PairRule>(r, step<PairRule>(r), s, m_notes);
            FloatRing ring;
            unpackFloat(r[at::sampleStart], s.base, tables, ring, m_notes);

            // the two samples mixed by the level word: the base sample by `level`, the second by what is left (RS: full while inside the second sample)
            const bool inside = s.base < m_secondLength;
            const int32_t level = r[levelWord];
            if(inside)
            {
                FloatRing second;
                unpackFloat(m_secondStart, s.base, tables, second, m_notes);
                const int32_t secondWord = kind == E12Kind::Rs ? maximumWord : std::clamp<int32_t>(maximumWord - level, minimumWord, maximumWord);
                const float a = mdvoice::word(level), b = mdvoice::word(secondWord);
                for(size_t j = 0; j < ringLength; ++j) ring.v[j] = ring.v[j] * a + second.v[j] * b;
            }
            else
            {
                const float a = mdvoice::word(level);
                for(size_t j = 0; j < ringLength; ++j) ring.v[j] *= a;
            }
            alignas(16) float gained[blockLength];
            firFloat(s, ring.v.data(), tables, gained, m_notes);
            int32_t env = r[at::envelope];
            const int32_t gainCoefficient = r[at::gainCoefficient];
            for(size_t k = 0; k < blockLength; ++k)
            {
                gained[k] = mdvoice::sat(gained[k] * mdvoice::word(env));
                env = lim(mpy(env, gainCoefficient));
            }
            r[at::envelope] = env;
            alignas(16) float filtered[blockLength];
            m_highPass.run(pairHighPassCoefficients(tables, r[Filter::qIndex], r[Filter::cutoffIndex], m_notes.outsideFilter), gained, filtered);
            for(size_t k = 0; k < blockLength; ++k) output[k] = filtered[k] * kOutputLevel;
            return true;
        }

    private:
        Record m_record{};
        int32_t m_secondStart = 0, m_secondLength = 0;   // y:$24 and y:$23, latched by the trigger
        e12play::BlockNotes m_notes{};
        bool m_prepared = false;
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        e12play::HighPassFloat m_highPass{};
    };

    // The default controls of a pair machine.
    inline E12PairCandidate::Controls defaultE12PairControls(const E12Kind kind, const E12FnaTables::View& tables)
    {
        E12PairCandidate::Controls c;
        E12PairCandidate::fromKnobs(kind, E12PairCandidate::defaultKnobs(), tables, c);
        return c;
    }
}
