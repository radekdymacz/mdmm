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
    // Independent source of the single-sample E12 machines (12-bit sample machines whose render is the shared routine at P:$103838: HT, LT, CP
    // and later CB CH OH CC TA TR), written from the arithmetic specified in docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review): the shared E12 playback core (fnaE12Core.h, signed
    // phase) plus the single-sample stages, per 32-sample block and forever (also after the sample has ended):
    //   gain       env_0 = the envelope word, env_{k+1} = 2 env_k DEC (the envelope also bends the pitch through BEND),
    //   level      v_k = limit(2 fir_k env_k),
    //   high-pass  a resonant second-order high-pass (HP = cut-off, HPQ = Q) with a 48-bit running accumulator, its state in the record.
    // No allocation, no locks. The record is the original's voice record (35 words, the same type as E12-BD's); every word is state or control.
    //
    // Quirks kept on purpose (all proven against the original, docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)): the voice never stops; a machine change (init) touches only the
    // descriptor index and four filter words (the low word of the filter output is not cleared), so position, envelope and retrigger words keep
    // their old values until the first trigger; a trigger restarts position, timer, count and envelope (to full scale) and latches the start
    // offset and the repeat count but does NOT reset the filter, so the ringing of the previous hit continues into the next one.
    class E12SingleCandidate
    {
    public:
        static constexpr size_t blockLength = e12play::blockLength;
        static constexpr size_t knobCount = e12writer::knobCount;   // PTCH DEC HP HPQ STRT RTRG RTIM BEND
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = e12writer::EffectiveWords;
        using KnobWords = e12writer::KnobWords;
        using Record = e12play::Record;
        using Tables = E12FnaTables::View;
        using Raw = e12writer::Raw;
        using Controls = e12writer::Controls;

        // Record words of the single-sample machines beyond the ones the core names: the filter words (e12play::FilterWords, fnaE12HighPass.h).
        using Filter = e12play::FilterWords;

        // The record word that the E12-CC writer fills with its y11 (a dead word: no E12 routine reads it).
        static constexpr size_t wordY11 = 0x0b;

        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validRaw(const Raw& r) { return e12writer::validRaw(r); }
        static bool validControls(const Controls& c) { return e12writer::validControls(c); }

        // ---- control laws ----
        // The CPU writer of a single-sample machine turns eight effective 14-bit words w0..w7 into the ten control words y1..y10 of the record. HT, LT and
        // CP (and CB and CH, later) share the writer at $203434, written below; a machine with its own writer (OH $20399e, CC and TR $202e9e/$2035fa, TA
        // $2037d6) adds a case to `hasWriter` and to `fromEffectiveWords`, nothing else of this class changes.
        // The laws shared by every E12 writer are in fnaE12Writer.h (y1 PTCH, y3 DEC, y8 BEND, y9 RTRG, y10 RTIM); the $203434 ones:
        //   y2 = 0
        //   y4 = w3 >> 7                                                   HPQ, 0..127: the index of the Q offsets
        //   y5 = clamp(((w0 * 0xcccd) >> 21) + (w2 >> 3) + 0x32, 0, 0x7ff)    HP, 50..2047: the cut-off position; follows the pitch (about 0.025 per step of w0)
        //   y6 = (w4 << 7) & 0x7fff80                                      STRT (0 .. a quarter of the sample)
        //   y7 = 0x7fffff
        //
        // E12-CC and E12-TR share one pitch law with E12-OH (the writers $202e9e and $2035fa, written below); E12-TA has its own ($2037d6). Their fourth knob is the
        // Q index like the $203434 machines (y4 = w3 >> 7); E12-CC also stores a dead copy of it in y11 (the firmware page names that knob STOP, but the writer
        // never lets it reach the end scale: y7 stays 0x7fffff), E12-TA and TR do not:
        //   CC, TR: d2 as for OH; y1 as for OH; y4 = w3 >> 7; y5 = clamp((w2 >> 3) + 0x32 + tdiv(d2, 40), 0, 0x7ff) (84..2047); y6 = (w4 << 7) & 0x7fff80;
        //           y7 = 0x7fffff; CC only: y11 = (w3 << 9) & 0x1fffe00
        //   TA:     d = w0 >> 6; y1 = PT[d & 127] << ((d >> 7) + 9) (two octaves, step 0.5 .. 1.9946); y4 = w3 >> 7;
        //           y5 = clamp((w2 >> 3) + (((w0 * 0xcccd) & 0xffffffff) >> 22) + 0x99, 0, 0x7ff) (153..2047); y6 = (w4 << 7) & 0x7fff80; y7 = 0x7fffff
        //
        // E12-OH has its own writer ($20399e): the fourth knob is STOP (the end scale of the sample), not HPQ, and the pitch law is narrower:
        //   d2 = tdiv(5 w0 - 0xa000, 6) + 0x2000                                           (1366 .. 15017)
        //   y1 = PT[(d2 >> 5) & 127] << ((d2 >> 12) + 8)                                   PTCH (knob 64: step 1.0, 3.3 octaves instead of 4)
        //   y4 = 0                                                                         no Q index: the filter index is always 0
        //   y5 = min(0x7ff, (w2 >> 3) + tdiv(d2, 40) + 0x32)                               HP (84..2047)
        //   y6 = (w4 << 9) & 0x1fffe00                                                     STRT (0 .. the whole sample)
        //   y7 = (w3 << 9) & 0x1fffe00                                                     STOP: the end scale, y1c = floor(length w3 / 16384)
        static constexpr bool hasWriter(const E12Kind kind)
        {
            return kind == E12Kind::Ht || kind == E12Kind::Lt || kind == E12Kind::Cp || kind == E12Kind::Cb || kind == E12Kind::Ch || kind == E12Kind::Oh ||
                kind == E12Kind::Cc || kind == E12Kind::Ta || kind == E12Kind::Tr;
        }
        static bool fromEffectiveWords(const E12Kind kind, const EffectiveWords& w, Raw& out)
        {
            if(!hasWriter(kind)) return false;
            for(const auto word : w) if(word > 16383) return false;
            Raw r;
            auto& y = r.y;
            if(kind == E12Kind::Oh)
            {
                const int64_t d2 = (5 * int64_t(w[0]) - 0xa000) / 6 + 0x2000;   // C++ division truncates toward zero, as the 68k's
                y[1] = e12writer::pt(d2 >> 5) << ((d2 >> 12) + 8);
                y[4] = 0;
                y[5] = std::min<int64_t>(0x7ff, (int64_t(w[2]) >> 3) + d2 / 40 + 0x32);
                y[6] = (int64_t(w[4]) << 9) & 0x1fffe00;
                y[7] = (int64_t(w[3]) << 9) & 0x1fffe00;
            }
            else if(kind == E12Kind::Cc || kind == E12Kind::Tr)
            {
                const int64_t d2 = (5 * int64_t(w[0]) - 0xa000) / 6 + 0x2000;
                y[1] = e12writer::pt(d2 >> 5) << ((d2 >> 12) + 8);
                y[4] = int64_t(w[3]) >> 7;
                y[5] = std::clamp<int64_t>((int64_t(w[2]) >> 3) + 0x32 + d2 / 0x28, 0, 0x7ff);
                y[6] = (int64_t(w[4]) << 7) & 0x7fff80;
                y[7] = 0x7fffff;
                if(kind == E12Kind::Cc) { y[11] = (int64_t(w[3]) << 9) & 0x1fffe00; r.hasY11 = true; }
            }
            else if(kind == E12Kind::Ta)
            {
                const int64_t d = int64_t(w[0]) >> 6;
                y[1] = e12writer::pt(d) << ((d >> 7) + 9);
                y[4] = int64_t(w[3]) >> 7;
                y[5] = std::clamp<int64_t>((int64_t(w[2]) >> 3) + (((int64_t(w[0]) * 0xcccd) & 0xffffffff) >> 22) + 0x99, 0, 0x7ff);
                y[6] = (int64_t(w[4]) << 7) & 0x7fff80;
                y[7] = 0x7fffff;
            }
            else
            {
                y[1] = e12writer::pitchWord(w[0]);
                y[4] = int64_t(w[3]) >> 7;
                y[5] = std::clamp<int64_t>(((int64_t(w[0]) * 0xcccd) >> 21) + (int64_t(w[2]) >> 3) + 0x32, 0, 0x7ff);
                y[6] = (int64_t(w[4]) << 7) & 0x7fff80;
                y[7] = 0x7fffff;
            }
            y[2] = 0;
            y[3] = e12writer::decayWord(w[1]);
            y[8] = e12writer::bendWord(w[7]);
            y[9] = e12writer::repeatWord(w[5]);
            y[10] = e12writer::intervalWord(w[6]);
            e12writer::finish(r);
            out = r;
            return true;
        }
        static bool fromKnobWords(const E12Kind kind, const KnobWords& words, Controls& out)
        {
            Controls next;
            next.words = words;
            EffectiveWords w{};
            for(size_t i = 0; i < knobCount; ++i) w[i] = words[i];
            if(!fromEffectiveWords(kind, w, next.raw)) return false;
            out = next;
            return true;
        }
        // One knob moved (index 0..7: PTCH DEC HP HPQ STRT RTRG RTIM BEND): the other words are kept; every control word is recomputed.
        static bool setWord(const E12Kind kind, Controls& c, size_t index, uint32_t word)
        {
            if(index >= knobCount || word > 16383) return false;
            KnobWords next = c.words;
            next[index] = uint16_t(word);
            return fromKnobWords(kind, next, c);
        }
        static bool validKnob(double knob) { return e12writer::validKnob(knob); }
        static bool fromKnobs(const E12Kind kind, const std::array<double, knobCount>& knobs, Controls& out)
        {
            KnobWords words{};
            for(size_t i = 0; i < knobCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            return fromKnobWords(kind, words, out);
        }
        // FNA's defaults (not recovered): PTCH 64 (native pitch), DEC 96, HP 0 (lowest cut-off), HPQ 0 (Q 0.51), STRT 0, RTRG 0, RTIM 0, BEND 64 (no bend).
        // E12-OH's fourth knob is STOP, whose default is 127 (the whole sample; 0 would stop the sample after its first block).
        static constexpr std::array<double, knobCount> defaultKnobs() { return {64, 96, 0, 0, 0, 0, 0, 64}; }
        static constexpr std::array<double, knobCount> defaultKnobs(const E12Kind kind)
        {
            return kind == E12Kind::Oh ? std::array<double, knobCount>{64, 96, 0, 127, 0, 0, 0, 64} : defaultKnobs();
        }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_record = {};
            m_notes = {};
            m_highPass.clear();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Writes the ten control words into the record (a note or a parameter change). The other record words are untouched.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validRaw(raw)) return false;
            for(size_t i = 1; i <= 9; ++i) m_record[i] = raw.y[i];
            m_record[e12play::at::interval] = raw.y[10];
            if(raw.hasY11) m_record[wordY11] = raw.y[11];
            return true;
        }
        [[nodiscard]] Raw controls() const
        {
            Raw raw;
            for(size_t i = 1; i <= 9; ++i) raw.y[i] = m_record[i];
            raw.y[10] = m_record[e12play::at::interval];
            return raw;   // y11 (E12-CC's dead copy of the fourth knob) is not reported: the record word keeps whatever it held
        }
        // Machine-change initialisation: the descriptor index is set to the machine's sample and four filter words are cleared (the low word of the
        // filter output is not). Position, envelope and retrigger words keep their values until the first trigger. Refused for a kind that is not a
        // single-sample machine.
        bool init(const E12Kind kind)
        {
            const size_t sample = E12FnaTables::singleSampleIndex(kind);
            if(!m_prepared || sample >= E12FnaTables::sampleKinds) return false;
            m_record[e12play::at::descriptor] = int32_t(sample);
            for(size_t i = Filter::outputSecond; i <= Filter::inputSecond; ++i) m_record[i] = 0;
            m_highPass.clear();
            return true;
        }
        // Trigger (a note): reads the descriptor of the record's sample index; restarts position, timer and counter, the envelope to full scale,
        // latches the start offset (length x STRT) and the repeat count. The filter state is kept. Refused (record untouched) when the index names
        // a sample the table source does not provide.
        bool trigger(const Tables& tables)
        {
            using namespace e12play;
            if(!m_prepared || !tables.valid()) return false;
            const int32_t k = m_record[at::descriptor];
            if(k < 0 || size_t(k) >= E12FnaTables::sampleKinds || !tables.samples[size_t(k)].words) return false;
            auto& r = m_record;
            const int32_t* entry = tables.descriptors + 3 * size_t(k);
            r[at::timerCount] = 0; r[at::timer] = 0; r[at::positionFrac] = 0;
            r[at::envelope] = 0x7fffff;
            r[at::sampleStart] = entry[0]; r[at::sampleLength] = entry[1]; r[at::descriptorThird] = entry[2];
            r[at::positionInt] = trxArith::lim(trxArith::mpy(r[at::sampleLength], r[at::start]));
            r[at::repeatCount] = r[at::repeat];
            return true;
        }
        [[nodiscard]] const Record& record() const { return m_record; }
        // Testing/continuation seam: any record of 24-bit words.
        bool setRecord(const Record& rec)
        {
            if(!m_prepared) return false;
            for(const int32_t w : rec) if(!validWord(w)) return false;
            m_record = rec;
            return true;
        }
        [[nodiscard]] const e12play::BlockNotes& notes() const { return m_notes; }

        // Renders the next 32 output words. Returns false (record and output untouched) when unprepared or the tables are incomplete.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace e12play;
            using namespace trxArith;
            if(!m_prepared || !tables.valid() || !tables.filterValid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            setLimit(r);
            layout<SingleRule>(r, step<SingleRule>(r), s, m_notes);
            unpack(r, tables, s, m_notes);

            // the envelope decays by DEC per sample; each output is its sample times the envelope at that sample
            std::array<int32_t, blockLength> level{};
            int32_t env = r[at::envelope];
            for(size_t k = 0; k < blockLength; ++k)
            {
                level[k] = lim(mpy(fir(s, tables, k, m_notes), env));
                env = lim(mpy(env, r[at::gainCoefficient]));
            }
            r[at::envelope] = env;
            highPass(tables, level, output);
            return true;
        }
        // The product path (mdvoice::VoicePath::Float, the default): the control path as integers, the audio in float (fnaE12Core.h, "The float render";
        // the high-pass in double). processWords stays the oracle. Output level: kOutputLevel x the original's word scale.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }
        static constexpr float kOutputLevel = 1.0f;
        bool processBlock(const Tables& tables, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(tables, output);
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }
        bool processFloat(const Tables& tables, Block& output)
        {
            using namespace e12play;
            using namespace trxArith;
            if(!m_prepared || !tables.valid() || !tables.filterValid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            setLimit(r);
            layout<SingleRule>(r, step<SingleRule>(r), s, m_notes);
            FloatRing ring;
            unpackFloat(r[at::sampleStart], s.base, tables, ring, m_notes);
            alignas(16) float level[blockLength];
            firFloat(s, ring.v.data(), tables, level, m_notes);
            int32_t env = r[at::envelope];
            const int32_t gainCoefficient = r[at::gainCoefficient];
            for(size_t k = 0; k < blockLength; ++k)
            {
                level[k] = mdvoice::sat(level[k] * mdvoice::word(env));
                env = lim(mpy(env, gainCoefficient));
            }
            r[at::envelope] = env;
            alignas(16) float filtered[blockLength];
            m_highPass.run(singleHighPassCoefficients(tables, r[Filter::qIndex], r[Filter::cutoffIndex], m_notes.outsideFilter), level, filtered);
            for(size_t k = 0; k < blockLength; ++k) output[k] = filtered[k] * kOutputLevel;
            return true;
        }

        // The five coefficients of the resonant high-pass for a Q index and a cut-off position (e12play::singleHighPassCoefficients).
        using HighPassCoefficients = e12play::HighPassCoefficients;
        static HighPassCoefficients highPassCoefficients(const Tables& tables, const int32_t qIndex, const int32_t cutoff, bool& outside)
        { return e12play::singleHighPassCoefficients(tables, qIndex, cutoff, outside); }

    private:
        // The resonant high-pass: coefficients from the Q index (y4) and the cut-off position (y5), then the recursion (fnaE12HighPass.h).
        void highPass(const Tables& tables, const std::array<int32_t, blockLength>& in, WordBlock& output)
        {
            auto& r = m_record;
            e12play::highPassRun(r, e12play::singleHighPassCoefficients(tables, r[Filter::qIndex], r[Filter::cutoffIndex], m_notes.outsideFilter), in, output);
        }

        Record m_record{};
        e12play::BlockNotes m_notes{};
        bool m_prepared = false;
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        e12play::HighPassFloat m_highPass{};
    };

    // The default controls of a single-sample machine (all zero for a kind whose writer is not written yet).
    inline E12SingleCandidate::Controls defaultE12SingleControls(const E12Kind kind)
    {
        E12SingleCandidate::Controls c;
        E12SingleCandidate::fromKnobs(kind, E12SingleCandidate::defaultKnobs(kind), c);
        return c;
    }
}
