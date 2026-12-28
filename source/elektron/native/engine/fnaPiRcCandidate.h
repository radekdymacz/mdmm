#pragma once

#include "fnaPiClusterB.h"
#include "fnaPiTables.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fna
{
    // Independent P-I-RC (physical-instrument ride cymbal, original id 70) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): words of 24 bits, accumulators of 56 bits held in an int64, a limiter on every accumulator-to-word move. Per
    // 32-sample block, forever (also while silent), it renders
    //   a Fibonacci noise source and a threshold "crackle" (noise above HARD raises a leaky envelope that multiplies the noise),
    //   a high-pass biquad (BR) and a low-pass biquad (AU) in series, each with a 48-bit carried accumulator and a two-sample skew,
    //   an amplitude gate (a linear attack ramp, then DEC once per two samples; GRAB's block-rate envelope chokes it),
    //   a four-line feedback delay network (taps 125 / 65 / 87 / 107 samples at full PTCH, one-pole damping AG, a 4x4 sign
    //     scatter scaled by 0.7071 C[RING]) in the TRACK's delay memory (pim::DelayRegion, shared with every other P-I machine),
    //   and a trigger click (16 samples of 0.8 full scale on the first block of a note) through the first biquad.
    // The output is 2 (0.9 (line 1 + line 2) + 0.1 gated input + click).
    //
    // The record is the original's: the nine CPU control words y1..y9, the state words y10..y39. recordWord() exposes them by
    // their original index for tests. The sine "GRAB" burst of a trigger block leaves exactly one word, in the DSP's scratch word
    // Y:$20, and the render READS Y:$20 before it writes it (the first crackle sample multiplies by it): Y:$20 belongs to the
    // track, not to the machine (pim::DelayRegion::y20); every cluster-B machine leaves the low word of its click biquad's
    // accumulator there. No allocation, no locks, no tables of its own (Tables borrows them).
    //
    // Lifecycle (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): init() runs on a MACHINE CHANGE only; it clears the filters and the damping states, points the
    // lines at the track's region, reseeds the noise, sets the crackle constants and the attack step, and OVERWRITES DEC with
    // 0x7fdf3b until the CPU uploads again. It does not touch the delay memory, the burst counter, the sine pointer, the gate or
    // the crackle envelope. trigger() restarts the gate (attack ramp), crackle envelope, choke envelope, click and burst; the
    // filters, damping states, delay lines and noise keep their state. Unreachable inputs (documented in docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): a record
    // whose filter index lies outside 0..127, a negative FDN index, or a sine pointer outside the sine table read the nearest
    // table entry / zero instead of the memory the original would read.
    class PiRcCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 8;                 // PTCH DEC HARD RING AG AU BR GRAB
        static constexpr int initHoldBlocks = 12;                    // CPU control upload lands about 12 blocks after an init
        static constexpr unsigned recordWordCount = 0x39;            // y1..y39
        // The record words this machine keeps, by original index (the others are the original's unused words: recordWord() reads 0,
        // setRecordWord() refuses them).
        static constexpr bool holdsWord(const unsigned i) { return (i >= 1 && i <= 9) || (i >= 0x10 && i <= 0x17) || (i >= 0x1c && i <= 0x39); }
        static constexpr int32_t attackStepConstant = 0x266666;      // y38, written by init
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. filterA / filterB: 512 words (128 records of T0..T3); decay: 512 words (C, the family loop-gain table);
        // decayLong: 228 words (DT[692..919], GRAB's table); sine: 32,768 words (the engine's generated oscillator table).
        struct Tables
        {
            const int32_t* filterA = nullptr;
            const int32_t* filterB = nullptr;
            const int32_t* decay = nullptr;
            const int32_t* decayLong = nullptr;
            const int32_t* sine = nullptr;
            [[nodiscard]] bool valid() const { return filterA && filterB && decay && sine; }
            [[nodiscard]] bool lawsValid() const { return decayLong != nullptr; }
            // The family View carries every table but the sine, which the caller supplies (GeneratedMdWave::data()).
            static Tables fromView(const PiFnaTables::View& view)
            {
                Tables t;
                t.filterA = view.filterA; t.filterB = view.filterB; t.decay = view.decay; t.decayLong = view.decayLong;
                return t;
            }
        };

        // The nine control words the CPU writer puts into the voice record (y1..y9), signed 24-bit. All nine are written together on
        // every upload; there is no note-only word.
        struct Raw
        {
            int32_t ptch = 0;   // y1 delay-period scale (taps = scale x tap), also the burst length
            int32_t dec = 0;    // y2 gate decay factor per two samples
            int32_t hard = 0;   // y3 crackle threshold (inverted), FDN index, click gain
            int32_t ring = 0;   // y4 FDN loop-gain index
            int32_t step = 0;   // y5 sine step of the burst (derived from PTCH by the CPU)
            int32_t ag = 0;     // y6 line damping
            int32_t au = 0;     // y7 table-B record (0..127)
            int32_t br = 0;     // y8 table-A record (0..127)
            int32_t grab = 0;   // y9 block-rate choke factor
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && ring == o.ring && step == o.step && ag == o.ag && au == o.au &&
                       br == o.br && grab == o.grab;
            }
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && validWord(r.dec) && validWord(r.hard) && validWord(r.ring) && validWord(r.step) && validWord(r.ag) &&
                   r.au >= 0 && r.au <= 127 && r.br >= 0 && r.br <= 127 && validWord(r.grab);
        }

        // ---- control laws (CPU writer $203fd2; eight effective 14-bit words, nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const Tables& tables)
        {
            if(index >= parameterCount || w > 16383) return false;
            switch(index)
            {
            case 0: raw.ptch = pim::cb::periodScale(w); raw.step = pim::cb::sineStep(raw.ptch, 0x40000000, 87); break;
            case 1: raw.dec = pim::cb::decayWord(w, 120); break;
            case 2: raw.hard = int32_t(0x7fffff - (w << 9)); break;
            case 3: raw.ring = int32_t((w << 6) + 0x40000); break;
            case 4: raw.ag = int32_t((w << 9) & 0x1fffe00); break;
            case 5: raw.au = int32_t(w >> 7); break;
            case 6: raw.br = int32_t(w >> 7); break;
            default:
                if(!tables.lawsValid()) return false;
                raw.grab = pim::cb::decayLongWord(w, tables.decayLong);
                break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const Tables& tables)
        {
            for(const auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) if(!setWord(next, i, words[i], tables)) return false;
            out = next;
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, const Tables& tables)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, tables);
        }
        // FNA's defaults (not recovered): every knob at 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64, 64, 64, 64, 64}; }
        // A pooled voice's semitone ratio: the delay periods follow the pitch (a higher note shortens the taps) and the burst's
        // sine step follows with them. Ratio 1 returns the controls untouched; the result stays a valid control set.
        static Raw pitched(Raw raw, const double ratio)
        {
            if(ratio == 1.0 || !(ratio > 0.0)) return raw;
            const double period = std::floor(double(raw.ptch) / ratio + 0.5), step = std::floor(double(raw.step) * ratio + 0.5);
            raw.ptch = int32_t(std::clamp(period, 1.0, 8388607.0));
            raw.step = int32_t(std::clamp(step, 0.0, double(std::max(raw.step, 0xbadc))));
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_voice = {};
            m_float.clear();
            m_attackStep = attackStepConstant;
            m_dsp = m_cpu = {};
            m_heldBlocks = 0;
            m_landing = false;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // The CPU's control upload. DEC is the only word an init overwrites: while the upload that follows an init is still to come
        // (initMachine) it waits for it; every other time all nine words reach the DSP at once.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = raw;
            const int32_t dec = m_dsp.dec;
            m_dsp = raw;
            if(m_heldBlocks > 0 || m_landing) m_dsp.dec = dec;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`. Exactly the original routine (no CPU upload follows by itself).
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            pim::cb::initVoice(m_voice, track);
            m_float.clear();
            m_attackStep = attackStepConstant;
            m_dsp.dec = 0x7fdf3b;
            return true;
        }
        // init() plus the CPU upload that follows it: DEC stays at the init value for initHoldBlocks blocks, then takes the CPU's.
        bool initMachine(const size_t track)
        {
            if(!init(track)) return false;
            m_heldBlocks = initHoldBlocks;
            m_landing = false;
            return true;
        }
        // Trigger: restarts the gate (attack ramp), crackle envelope, choke envelope, click flag, burst counter and sine pointer.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& v = m_voice;
            v.attack = m_attackStep;
            v.gain = 0;
            v.burstCounter = 0;
            v.envelope = v.choke = v.flag = 0x7fffff;
            v.reserved36 = 0xc8;
            v.sinePointer = 0x14a000;
            return true;
        }
        [[nodiscard]] int heldBlocks() const { return m_heldBlocks; }

        // The record by its original word index (1..0x39); 0 when the index is not a word of this machine. Test seam.
        [[nodiscard]] int32_t recordWord(const unsigned index) const
        {
            const int32_t* word = slot(index);
            return word ? *word : 0;
        }
        // Writes a record word (a test seam: the CPU control words go straight to the DSP, no hold). Rejects words outside 24 bits.
        bool setRecordWord(const unsigned index, const int32_t value)
        {
            int32_t* word = slot(index);
            if(!m_prepared || !word || !validWord(value)) return false;
            *word = value;
            return true;
        }
        // Drops any pending init hold (a test seam for the exact record replays).
        void releaseHold() { m_heldBlocks = 0; m_landing = false; }

        // Renders the next 32 output words into `out`, reading and writing the track's delay region (and its Y:$20 word). Returns
        // false (state, delay memory and output untouched) when unprepared or when a table or the region is missing.
        bool processWords(const Tables& tables, pim::DelayRegion& region, WordBlock& out)
        {
            using namespace pim;
            using namespace pim::cb;
            if(!m_prepared || !tables.valid() || !region.valid()) return false;
            if(m_landing) { m_dsp.dec = m_cpu.dec; m_landing = false; }
            auto& v = m_voice;
            const Raw& c = m_dsp;
            int32_t scratch = region.readY20();

            // 1. block-rate choke envelope (GRAB)
            v.choke = lim(mpy(v.choke, c.grab));
            const bool choked = v.choke < 0x54;

            // 2. noise
            std::array<int32_t, 32> n{};
            noise(v.noiseU, v.noiseV, n);

            // 3. the sine burst: only its first word survives, added into Y:$20
            {
                uint32_t pairs = 0;
                if(burstWindow(v.burstCounter, lim(mpy(c.ptch, 0x41) >> 2), pairs))
                    v.sinePointer = walkSine(SineView{tables.sine}, v.sinePointer, c.step, pairs, [&](const uint32_t j, const int32_t word)
                                             { if(j == 0) scratch = lim(wrap56(up24(scratch) + mpy(0x733333, word))); });
            }

            // 4. crackle: threshold HARD, amount scaled by 1 - HARD, the first sample multiplies by Y:$20
            WordBlock crackled{};
            {
                const int32_t amount = lim(mpy(v.crackleAmount, lim(up24(0x7fffff) - up24(c.hard))));
                crackle(v.envelope, c.hard, amount, v.crackleLeak, n.data(), scratch, crackled);
            }

            // 5. two biquads in series (BR table A, AU table B), each stage's input the previous stream delayed two samples
            WordBlock stream{};
            {
                const int32_t aPrev = v.filterA.outPrev, aLast = v.filterA.outLast;
                WordBlock a{};
                biquad(coefficients(tables.filterA, c.br), v.filterA, crackled, a);
                const WordBlock inputB = skewed(aPrev, aLast, a);
                const int32_t bPrev = v.filterB.outPrev, bLast = v.filterB.outLast;
                WordBlock b{};
                biquad(coefficients(tables.filterB, c.au), v.filterB, inputB, b);
                stream = skewed(bPrev, bLast, b);
            }

            // 6. amplitude gate
            gate(v.gain, v.attack, choked ? 0x666666 : c.dec, stream);

            // 7. four-line feedback delay network
            WordBlock network{};
            {
                int32_t index = lim(wrap56(mpy(c.hard, 0x7fdf3b) + up24(c.ring)));
                if(choked) index = 0xccccd;
                fdnRun(fdn, region, v.pointer, v.damping, c.ptch, loopGain(tables.decay, lim(mpy(0x1ff, index))), dampingCoefficient(c.ag),
                       stream, network);
            }

            // 8. trigger click: 16 samples of 0.8 full scale through BR, numerator scaled by 1 - HARD
            {
                WordBlock click{};
                if(v.flag != 0) for(size_t i = 0; i < 16; ++i) click[i] = 0x666666;
                const int32_t gain = lim(up24(0x7fffff) - up24(c.hard));
                clickMix(scaledCoefficients(tables.filterA, c.br, gain), v.click, click, network, region, out);
                v.flag = 0;
            }
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (noise words, burst, thresholds, coefficient words, pointers, the gate's
        // attack decision) stays integer per block, the audio runs in float (pim::cb::*Float, fnaPiClusterB.h); Exact renders processWords, the oracle.
        void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Float output: word / 2^23 on the oracle path.
        bool processBlock(const Tables& tables, pim::DelayRegion& region, Block& output)
        {
            if(m_path == mdvoice::VoicePath::Float) return processFloat(tables, region, output);
            WordBlock words{};
            if(!processWords(tables, region, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

        // One block in float. Output level: kOutputLevel x the original's word scale (a default hit at the MD internal level).
        static constexpr float kOutputLevel = 1.0f;
        bool processFloat(const Tables& tables, pim::DelayRegion& region, Block& out)
        {
            using namespace pim;
            using namespace pim::cb;
            if(!m_prepared || !tables.valid() || !region.valid()) return false;
            if(m_landing) { m_dsp.dec = m_cpu.dec; m_landing = false; }
            auto& v = m_voice;
            auto& f = m_float;
            const Raw& c = m_dsp;
            int32_t scratch = region.readY20();

            // 1. block-rate choke envelope (GRAB)
            v.choke = lim(mpy(v.choke, c.grab));
            const bool choked = v.choke < 0x54;

            // 2. noise
            std::array<int32_t, 32> n{};
            noise(v.noiseU, v.noiseV, n);

            // 3. the sine burst: only its first word survives, added into Y:$20
            {
                uint32_t pairs = 0;
                if(burstWindow(v.burstCounter, lim(mpy(c.ptch, 0x41) >> 2), pairs))
                    v.sinePointer = walkSine(SineView{tables.sine}, v.sinePointer, c.step, pairs, [&](const uint32_t j, const int32_t word)
                                             { if(j == 0) scratch = lim(wrap56(up24(scratch) + mpy(0x733333, word))); });
            }

            // 4. crackle: threshold HARD, amount scaled by 1 - HARD, the first sample multiplies by Y:$20
            alignas(16) float crackled[blockLength];
            {
                const int32_t amount = lim(mpy(v.crackleAmount, lim(up24(0x7fffff) - up24(c.hard))));
                crackleFloat(v.envelope, c.hard, amount, v.crackleLeak, n.data(), scratch, crackled);
            }

            // 5. two biquads in series (BR table A, AU table B), each stage's input the previous stream delayed two samples
            alignas(16) float stream[blockLength];
            {
                const double aPrev = f.filterA.outPrev, aLast = f.filterA.outLast;
                alignas(16) float a[blockLength], inputB[blockLength], b[blockLength];
                biquadFloat(floatCoefficients(coefficients(tables.filterA, c.br)), f.filterA, crackled, a);
                skewedFloat(aPrev, aLast, a, inputB);
                const double bPrev = f.filterB.outPrev, bLast = f.filterB.outLast;
                biquadFloat(floatCoefficients(coefficients(tables.filterB, c.au)), f.filterB, inputB, b);
                skewedFloat(bPrev, bLast, b, stream);
            }

            // 6. amplitude gate
            gateFloat(v.gain, v.attack, choked ? 0x666666 : c.dec, stream);

            // 7. four-line feedback delay network
            alignas(16) float network[blockLength];
            {
                int32_t index = lim(wrap56(mpy(c.hard, 0x7fdf3b) + up24(c.ring)));
                if(choked) index = 0xccccd;
                fdnRunFloat(fdn, region, v.pointer, f.damping, c.ptch, loopGain(tables.decay, lim(mpy(0x1ff, index))), dampingCoefficient(c.ag),
                       stream, network);
            }

            // 8. trigger click: 16 samples of 0.8 full scale through BR, numerator scaled by 1 - HARD
            {
                WordBlock click{};
                if(v.flag != 0) for(size_t i = 0; i < 16; ++i) click[i] = 0x666666;
                const int32_t gain = lim(up24(0x7fffff) - up24(c.hard));
                clickMixFloat(scaledCoefficients(tables.filterA, c.br, gain), v.click, click, network, region, out.data());
                if(kOutputLevel != 1.0f) for(auto& o : out) o *= kOutputLevel;
                v.flag = 0;
            }
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

    private:
        static constexpr pim::cb::Fdn fdn{{125, 65, 87, 107}, 0x733333, 0xccccd, 0x59999a};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.ring;
            case 5: return &m_dsp.step;
            case 6: return &m_dsp.ag;
            case 7: return &m_dsp.au;
            case 8: return &m_dsp.br;
            case 9: return &m_dsp.grab;
            case 0x38: return &m_attackStep;
            default: return pim::cb::voiceSlot(const_cast<pim::cb::Voice&>(m_voice), index);
            }
        }

        Raw m_dsp{}, m_cpu{};
        pim::cb::Voice m_voice{};
        pim::cb::FloatVoice m_float{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        int32_t m_attackStep = attackStepConstant;   // y38
        int m_heldBlocks = 0;
        bool m_landing = false;
        bool m_prepared = false;
    };

    // FNA's default P-I-RC controls: the default knobs through the laws.
    inline PiRcCandidate::Raw defaultPiRcControls(const PiRcCandidate::Tables& tables)
    {
        PiRcCandidate::Raw raw;
        PiRcCandidate::fromKnobs(PiRcCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
