#pragma once

#include "fnaE12Core.h"
#include "fnaE12Writer.h"
#include "fnaMdVoiceFloat.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent E12-BD (12-bit sample kick, original id 48) source, written from the arithmetic specified in docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review): the shared E12
    // playback core (fnaE12Core.h) plus the BD-only gain stage. Per 32-sample block, forever (also after the sample has ended), it renders the
    // factory kick sample (descriptor 7) read at a pitch-controlled rate with a pitch-bend envelope, optionally retriggered by a timer, through a
    // four-tap interpolation table, times a decaying gain with a faster-decaying "snap" boost:
    //   g_k = env_{k+1} + 4 env_k snap_{k+1},  env_{k+1} = 2 env_k DEC,  snap_{k+1} = 2 snap_k SPLN,  out_k = limit(16 * 2 * fir_k * g_k).
    // No allocation, no locks. The record is the original's voice record (35 words); every word is state or control exactly as in the original.
    //
    // Quirks kept on purpose (all proven against the original, docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)): the table is indexed by the UNSIGNED phase (a half-sample timing
    // sawtooth); the voice never stops (it parks at position = length and reads the zero padding while the gain keeps decaying); a machine change
    // (init) touches only the descriptor index and four unused words, so position, envelope, snap and retrigger words keep their old values until
    // the first trigger; a trigger restarts position, timer, gain and snap state and latches the start offset, the snap start and the repeat count.
    class E12BdCandidate
    {
    public:
        static constexpr size_t blockLength = e12play::blockLength;
        static constexpr size_t knobCount = e12writer::knobCount;           // PTCH DEC SNAP SPLN STRT RTRG RTIM BEND
        static constexpr size_t effectiveWordCount = e12writer::knobCount;  // the CPU writer reads the same eight effective 14-bit words
        static constexpr size_t descriptorIndex = E12FnaTables::bdSampleIndex;
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = e12writer::EffectiveWords;
        using KnobWords = e12writer::KnobWords;
        using Record = e12play::Record;
        using Tables = E12FnaTables::View;
        // The ten control words the CPU writer puts into the voice record (y1..y10, y[0] unused), signed 24-bit, and what a track stores.
        using Raw = e12writer::Raw;
        using Controls = e12writer::Controls;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validRaw(const Raw& r) { return e12writer::validRaw(r); }
        static bool validControls(const Controls& c) { return e12writer::validControls(c); }

        // ---- control laws (CPU writer $202948): eight effective 14-bit words w0..w7 -> y1..y10 ----
        // The laws shared by every E12 writer are in fnaE12Writer.h (PT, DT, K = 3000, tdiv truncating):
        //   y1  PTCH   y2 = 0   y3  DEC   y8  BEND   y9  RTRG   y10 RTIM (at least 0x11)
        // and the ones of the kick:
        //   y4  = (w2 << 9) & 0x1fffe00                                                             SNAP
        //   y5  = DT[w3 >> 5]                                                                       SPLN
        //   y6  = (w4 << 7) & 0x7fff80                                                              STRT
        //   y7  = 0x7fffff
        static bool fromEffectiveWords(const EffectiveWords& w, Raw& out)
        {
            for(const auto word : w) if(word > 16383) return false;
            Raw r;
            auto& y = r.y;
            y[1] = e12writer::pitchWord(w[0]);
            y[2] = 0;
            y[3] = e12writer::decayWord(w[1]);
            y[4] = (int64_t(w[2]) << 9) & 0x1fffe00;
            y[5] = e12writer::dt(int64_t(w[3]) >> 5);
            y[6] = (int64_t(w[4]) << 7) & 0x7fff80;
            y[7] = 0x7fffff;
            y[8] = e12writer::bendWord(w[7]);
            y[9] = e12writer::repeatWord(w[5]);
            y[10] = e12writer::intervalWord(w[6]);
            e12writer::finish(r);
            out = r;
            return true;
        }
        static bool fromKnobWords(const KnobWords& words, Controls& out)
        {
            Controls next;
            next.words = words;
            EffectiveWords w{};
            for(size_t i = 0; i < knobCount; ++i) w[i] = words[i];
            if(!fromEffectiveWords(w, next.raw)) return false;
            out = next;
            return true;
        }
        // One knob moved (index 0..7: PTCH DEC SNAP SPLN STRT RTRG RTIM BEND): the other words are kept; every control word is recomputed.
        static bool setWord(Controls& c, size_t index, uint32_t word)
        {
            if(index >= knobCount || word > 16383) return false;
            KnobWords next = c.words;
            next[index] = uint16_t(word);
            return fromKnobWords(next, c);
        }
        static bool validKnob(double knob) { return e12writer::validKnob(knob); }
        static bool fromKnobs(const std::array<double, knobCount>& knobs, Controls& out)
        {
            KnobWords words{};
            for(size_t i = 0; i < knobCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            return fromKnobWords(words, out);
        }
        // FNA's defaults (not recovered): PTCH 64 (native pitch), DEC 96, SNAP 0, SPLN 64, STRT 0, RTRG 0, RTIM 0, BEND 64 (no bend).
        static constexpr std::array<double, knobCount> defaultKnobs() { return {64, 96, 0, 64, 0, 0, 0, 64}; }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_record = {};
            m_notes = {};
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
            return true;
        }
        [[nodiscard]] Raw controls() const
        {
            Raw raw;
            for(size_t i = 1; i <= 9; ++i) raw.y[i] = m_record[i];
            raw.y[10] = m_record[e12play::at::interval];
            return raw;
        }
        // Machine-change initialisation: the descriptor index is set to the kick's and four unused words are cleared. Position, envelope, snap and
        // retrigger words keep their values until the first trigger.
        bool init()
        {
            if(!m_prepared) return false;
            m_record[e12play::at::descriptor] = int32_t(descriptorIndex);
            for(size_t i = 0x17; i <= 0x1a; ++i) m_record[i] = 0;
            return true;
        }
        // Trigger (a note): reads the descriptor of the record's sample index; restarts position, timer, counter and snap state, the envelope to 1/16,
        // latches the snap start, the start offset (length x STRT) and the repeat count. Refused (record untouched) when the index names a sample the
        // table source does not provide.
        bool trigger(const Tables& tables)
        {
            using namespace e12play;
            if(!m_prepared || !tables.valid()) return false;
            const int32_t k = m_record[at::descriptor];
            if(k < 0 || size_t(k) >= E12FnaTables::sampleKinds || !tables.samples[size_t(k)].words) return false;
            auto& r = m_record;
            const int32_t* entry = tables.descriptors + 3 * size_t(k);
            r[at::timerCount] = 0; r[at::timer] = 0; r[at::blockCounter] = 0; r[at::positionFrac] = 0;
            r[at::envelope] = 0x7fffff >> 4;
            r[at::snapState] = r[at::snapStart];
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
            if(!m_prepared || !tables.valid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            r[at::latchedSnap] = r[at::snapCoefficient];
            r[at::blockCounter] = wrap24(int64_t(r[at::blockCounter]) + 1);
            setLimit(r);
            layout<BdRule>(r, step<BdRule>(r), s, m_notes);
            unpack(r, tables, s, m_notes);

            // gains: the envelope decays by DEC per sample, the snap state by SPLN; each output's gain is the next envelope value plus 4 envelope x next snap
            std::array<int32_t, blockLength> gain{};
            int32_t env = r[at::envelope], snap = r[at::snapState];
            for(size_t k = 0; k < blockLength; ++k)
            {
                snap = lim(mpy(snap, r[at::latchedSnap]));
                const int64_t decayed = mpy(env, r[at::gainCoefficient]);
                gain[k] = lim(wrap56(2 * mpy(env, snap) + decayed));
                env = lim(decayed);
            }
            r[at::envelope] = env;
            r[at::snapState] = snap;

            for(size_t k = 0; k < blockLength; ++k)
                output[k] = lim(wrap56(mpy(fir(s, tables, k, m_notes), gain[k]) * 16));
            return true;
        }
        // The product path (mdvoice::VoicePath::Float, the default): the same control path (positions, envelope and snap words, record) as integers, the
        // audio in float (fnaE12Core.h, "The float render"). processWords stays the oracle. Output level: kOutputLevel x the original's word scale.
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
            if(!m_prepared || !tables.valid()) return false;
            auto& r = m_record;
            m_notes = {};
            Scratch s;
            r[at::latchedSnap] = r[at::snapCoefficient];
            r[at::blockCounter] = wrap24(int64_t(r[at::blockCounter]) + 1);
            setLimit(r);
            layout<BdRule>(r, step<BdRule>(r), s, m_notes);
            FloatRing ring;
            unpackFloat(r[at::sampleStart], s.base, tables, ring, m_notes);
            alignas(16) float sample[blockLength];
            firFloat(s, ring.v.data(), tables, sample, m_notes);

            // the gain words are control (they stay exact); out = limit(16 x sample x gain)
            int32_t env = r[at::envelope], snap = r[at::snapState];
            const int32_t gainCoefficient = r[at::gainCoefficient], latched = r[at::latchedSnap];
            alignas(16) float gain[blockLength];
            for(size_t k = 0; k < blockLength; ++k)
            {
                snap = lim(mpy(snap, latched));
                const int64_t decayed = mpy(env, gainCoefficient);
                gain[k] = mdvoice::word(lim(wrap56(2 * mpy(env, snap) + decayed)));
                env = lim(decayed);
            }
            r[at::envelope] = env;
            r[at::snapState] = snap;
            for(size_t k = 0; k < blockLength; ++k) output[k] = mdvoice::sat(16.0f * sample[k] * gain[k]) * kOutputLevel;
            return true;
        }

    private:
        Record m_record{};
        e12play::BlockNotes m_notes{};
        bool m_prepared = false;
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
    };

    inline E12BdCandidate::Controls defaultE12BdControls()
    {
        E12BdCandidate::Controls c;
        E12BdCandidate::fromKnobs(E12BdCandidate::defaultKnobs(), c);
        return c;
    }
}
