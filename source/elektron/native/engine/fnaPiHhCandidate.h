#pragma once

#include "fnaPiClusterB.h"
#include "fnaPiTables.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fna
{
    // Independent P-I-HH (physical-instrument hi-hat, original id 72) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): words of 24 bits, accumulators of 56 bits held in an int64, a limiter on every accumulator-to-word move. A
    // sibling of P-I-RC and P-I-CC (engine/fnaPiClusterB.h holds the stages they share). Per 32-sample block, forever, it renders
    //   a "close" envelope (CLOS: y39 times CLOS per block; the block in which it falls to 0x54 closes the hat: the crackle becomes
    //     dense and loud, the gate gets a +0.1 kick that fades by 0.9 per block, and the decay becomes fast),
    //   Fibonacci noise (34 words) and a threshold crackle (threshold CLSN while open, amount 0.04, leak 0.95, a +0.4 kick of its
    //     envelope when the 32nd noise word is at least 0.95),
    //   a high-pass biquad (BR) and a low-pass biquad whose table-B record is AU times the latched gate gain, in series,
    //   a 0.2 full-scale sine burst ADDED onto the first 2 x pairs samples of the filtered signal (length from PTCH),
    //   an amplitude gate (DEC once per two samples, kicked back to full scale by every note),
    //   a four-line feedback delay network (taps 249 / 73 / 117 / 133 samples at full PTCH, one-pole damping AG, a 4x4 sign
    //     scatter scaled by 0.7071 C[RING]) in the TRACK's delay memory (pim::DelayRegion),
    //   and a trigger click (8 samples of 0.8 full scale) through table-A record 127 scaled by 0.8.
    // The output is 2 (0.9897 (line 1 + line 2) + 0.5 gated input + click).
    //
    // The record is the original's (y1..y9 from the CPU, y10..y3c); recordWord() exposes it by original index. HH reads no foreign
    // scratch (the first crackle sample uses the same block's 33rd noise word) but LEAVES the low word of its click biquad's
    // accumulator in the DSP's scratch word Y:$20 (pim::DelayRegion::y20), which P-I-RC and P-I-CC read on their next render.
    // The close flag is 0x20000 (MSB-aligned), not 2, so the halved-pitch branch of the FDN (flag == 2) is dead in practice but is
    // modelled (a record whose flag is 2 halves the PTCH offsets). No allocation, no locks.
    //
    // Lifecycle (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): init() runs on a MACHINE CHANGE only; it clears the filters and damping states and the latched level,
    // points the lines at the track's region, reseeds the noise, sets the crackle constants and OVERWRITES DEC with 0x7fdf3b until the
    // CPU uploads again. It does not touch the delay memory, the gate gain, the burst counter, the sine pointer or the crackle
    // envelope. trigger() re-arms the crackle constants, the close envelope, the click, the burst and the gain kick (the gate gain
    // saturates in the next block and the latched level becomes full scale); the filters, damping states, delay lines, noise,
    // crackle envelope and latched level keep their state. Unreachable inputs (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): a filter record index outside 0..127
    // (a negative latched level), a negative FDN index or a sine pointer outside the sine table read the nearest table entry / zero
    // instead of the memory the original would read.
    class PiHhCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 8;                 // PTCH DEC CLSN RING AG AU BR CLOS
        static constexpr int initHoldBlocks = 12;                    // CPU control upload lands about 12 blocks after an init
        static constexpr unsigned recordWordCount = 0x3c;            // y1..y3c
        // The record words this machine keeps, by original index (the others are the original's unused words: recordWord() reads 0,
        // setRecordWord() refuses them).
        static constexpr bool holdsWord(const unsigned i) { return (i >= 1 && i <= 9) || (i >= 0x10 && i <= 0x17) || (i >= 0x1c && i <= 0x3c); }
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. filterA / filterB: 512 words; decay: 512 words (C); decayLong: 228 words (DT[692..919]); sine: 32,768 words (the
        // engine's generated oscillator table).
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

        // The nine control words the CPU writer puts into the voice record (y1..y9), signed 24-bit. Written together on every upload.
        struct Raw
        {
            int32_t ptch = 0;   // y1 delay-period scale (taps = scale x tap), also the burst length
            int32_t dec = 0;    // y2 gate decay factor per two samples
            int32_t clsn = 0;   // y3 crackle threshold (rises with the knob)
            int32_t ring = 0;   // y4 FDN loop-gain index
            int32_t step = 0;   // y5 sine step of the burst (derived from PTCH by the CPU)
            int32_t ag = 0;     // y6 line damping
            int32_t au = 0;     // y7 table-B scale (0..127)
            int32_t br = 0;     // y8 table-A record (0..127)
            int32_t clos = 0;   // y9 close-envelope factor per block
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && clsn == o.clsn && ring == o.ring && step == o.step && ag == o.ag && au == o.au &&
                       br == o.br && clos == o.clos;
            }
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && validWord(r.dec) && validWord(r.clsn) && validWord(r.ring) && validWord(r.step) && validWord(r.ag) &&
                   r.au >= 0 && r.au <= 127 && r.br >= 0 && r.br <= 127 && validWord(r.clos);
        }

        // ---- control laws (CPU writer $204216; eight effective 14-bit words, nominal word = 128 * knob) ----
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const Tables& tables)
        {
            if(index >= parameterCount || w > 16383) return false;
            switch(index)
            {
            case 0: raw.ptch = pim::cb::periodScale(w); raw.step = pim::cb::sineStep(raw.ptch, 0x20000000, 73); break;
            case 1: raw.dec = pim::cb::decayWord(w, 120); break;
            case 2: raw.clsn = int32_t((w << 9) & 0x1fffe00); break;
            case 3: raw.ring = int32_t((w << 4) + 0x40000); break;
            case 4: raw.ag = int32_t((w << 9) & 0x1fffe00); break;
            case 5: raw.au = int32_t(w >> 7); break;
            case 6: raw.br = int32_t(w >> 7); break;
            default:
                if(!tables.decayLong) return false;
                raw.clos = pim::cb::decayLongWord(w, tables.decayLong);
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
        // A pooled voice's semitone ratio: the delay periods follow the pitch and the burst's sine step follows with them. Ratio 1
        // returns the controls untouched; the result stays a valid control set.
        static Raw pitched(Raw raw, const double ratio)
        {
            if(ratio == 1.0 || !(ratio > 0.0)) return raw;
            const double period = std::floor(double(raw.ptch) / ratio + 0.5), step = std::floor(double(raw.step) * ratio + 0.5);
            raw.ptch = int32_t(std::clamp(period, 1.0, 8388607.0));
            raw.step = int32_t(std::clamp(step, 0.0, double(std::max(raw.step, 0x7fff))));
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_voice = {};
            m_float.clear();
            m_extra = {};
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
            m_extra.latch = 0;
            m_extra.reserved38 = 0xccccd;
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
        // Trigger: re-arms the open crackle constants, the close envelope, the click flag, the burst counter and sine pointer, and
        // kicks the gate gain to full scale in the next block. Keeps the filters, damping states, delay lines, noise and envelopes.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& v = m_voice;
            v.crackleAmount = pim::cb::constantAmount; v.crackleLeak = pim::cb::constantLeak; v.threshold = pim::cb::constantThreshold;
            m_extra.kickRatio = 0;
            v.attack = 0;
            v.burstCounter = 0;
            v.choke = v.flag = m_extra.kick = 0x7fffff;
            v.reserved36 = 0xc8;
            v.sinePointer = 0x14a000;
            return true;
        }
        [[nodiscard]] int heldBlocks() const { return m_heldBlocks; }

        // The record by its original word index (1..0x3c); 0 when the index is not a word of this machine. Test seam.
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
            auto& x = m_extra;
            const Raw& c = m_dsp;

            // 1. close envelope: while it is above 0x54 the threshold follows CLSN; the block it falls to 0x54 closes the hat
            {
                const int64_t next = mpy(v.choke, c.clos);
                if(next > up24(0x54)) v.threshold = lim(wrap56(up24(c.clsn) - up24(0x4ccccd)));
                else if(!(up24(v.choke) - up24(0x54) < 0))
                {
                    v.flag = 0x20000;
                    v.crackleAmount = 0xccccd; v.crackleLeak = 0x75c28f; v.threshold = 0xccccd;
                    x.kick = 0xccccd; x.kickRatio = 0x733333;
                }
                v.choke = lim(next);
            }
            const bool closed = v.choke < 0x54;

            // 2. gain kick: the gate gain is refilled by y3b, which falls by y3c per block; the level latches while a flag is up
            {
                const int32_t refill = x.kick;
                x.kick = lim(mpy(x.kickRatio, refill));
                const int64_t filled = wrap56(up24(v.gain) + up24(refill));
                v.gain = lim(filled);
                if(v.flag != 0) x.latch = lim(filled);
            }

            // 3. noise: 34 words, the 33rd (index 32) stands in for the word before the block
            std::array<int32_t, 34> n{};
            noise(v.noiseU, v.noiseV, n);

            // 4. crackle, and its kick when the 32nd noise word is at least 0.95
            WordBlock crackled{};
            crackle(v.envelope, v.threshold, v.crackleAmount, v.crackleLeak, n.data(), n[32], crackled);
            if(n[31] >= 0x79999a) v.envelope = lim(wrap56(up24(v.envelope) + up24(0x333333)));

            // 5. two biquads in series: BR (table A), AU x the latched gain (table B)
            WordBlock stream{};
            {
                const int32_t aPrev = v.filterA.outPrev, aLast = v.filterA.outLast;
                WordBlock a{};
                biquad(coefficients(tables.filterA, c.br), v.filterA, crackled, a);
                const WordBlock inputB = skewed(aPrev, aLast, a);
                const int32_t bPrev = v.filterB.outPrev, bLast = v.filterB.outLast;
                WordBlock b{};
                biquad(coefficients(tables.filterB, (int64_t(x.latch) * c.au) >> 23), v.filterB, inputB, b);
                stream = skewed(bPrev, bLast, b);
            }

            // 6. sine burst: 0.2 full scale added onto the first 2 x pairs samples (65 on a note or close block, else from PTCH)
            {
                uint32_t pairs = 0;
                if(burstWindow(v.burstCounter, lim(mpy(v.flag != 0 ? 0x733333 : c.ptch, 0x49)), pairs))
                    v.sinePointer = walkSine(SineView{tables.sine}, v.sinePointer, c.step, pairs, [&](const uint32_t j, const int32_t word)
                                             { if(j < blockLength) stream[j] = lim(wrap56(up24(stream[j]) + mpy(word, 0x19999a))); });
            }

            // 7. amplitude gate
            gate(v.gain, v.attack, closed ? 0x7f8d50 : c.dec, stream);

            // 8. four-line feedback delay network (a record with flag 2 halves the offsets: dead for HH alone)
            WordBlock network{};
            fdnRun(fdn, region, v.pointer, v.damping, v.flag == 2 ? lim(mpy(c.ptch, 0x400000)) : c.ptch,
                   loopGain(tables.decay, lim(mpy(0x1f4, c.ring))), dampingCoefficient(c.ag), stream, network);

            // 9. trigger click: 8 samples of 0.8 full scale on the trigger block only, through table-A record 127 scaled by 0.8
            {
                WordBlock click{};
                if(v.flag == 0x7fffff) for(size_t i = 0; i < 8; ++i) click[i] = 0x666666;
                clickMix(scaledCoefficients(tables.filterA, 127, 0x666666), v.click, click, network, region, out);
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
            auto& x = m_extra;
            const Raw& c = m_dsp;

            // 1. close envelope: while it is above 0x54 the threshold follows CLSN; the block it falls to 0x54 closes the hat
            {
                const int64_t next = mpy(v.choke, c.clos);
                if(next > up24(0x54)) v.threshold = lim(wrap56(up24(c.clsn) - up24(0x4ccccd)));
                else if(!(up24(v.choke) - up24(0x54) < 0))
                {
                    v.flag = 0x20000;
                    v.crackleAmount = 0xccccd; v.crackleLeak = 0x75c28f; v.threshold = 0xccccd;
                    x.kick = 0xccccd; x.kickRatio = 0x733333;
                }
                v.choke = lim(next);
            }
            const bool closed = v.choke < 0x54;

            // 2. gain kick: the gate gain is refilled by y3b, which falls by y3c per block; the level latches while a flag is up
            {
                const int32_t refill = x.kick;
                x.kick = lim(mpy(x.kickRatio, refill));
                const int64_t filled = wrap56(up24(v.gain) + up24(refill));
                v.gain = lim(filled);
                if(v.flag != 0) x.latch = lim(filled);
            }

            // 3. noise: 34 words, the 33rd (index 32) stands in for the word before the block
            std::array<int32_t, 34> n{};
            noise(v.noiseU, v.noiseV, n);

            // 4. crackle, and its kick when the 32nd noise word is at least 0.95
            alignas(16) float crackled[blockLength];
            crackleFloat(v.envelope, v.threshold, v.crackleAmount, v.crackleLeak, n.data(), n[32], crackled);
            if(n[31] >= 0x79999a) v.envelope = lim(wrap56(up24(v.envelope) + up24(0x333333)));

            // 5. two biquads in series: BR (table A), AU x the latched gain (table B)
            alignas(16) float stream[blockLength];
            {
                const double aPrev = f.filterA.outPrev, aLast = f.filterA.outLast;
                alignas(16) float a[blockLength], inputB[blockLength], b[blockLength];
                biquadFloat(floatCoefficients(coefficients(tables.filterA, c.br)), f.filterA, crackled, a);
                skewedFloat(aPrev, aLast, a, inputB);
                const double bPrev = f.filterB.outPrev, bLast = f.filterB.outLast;
                biquadFloat(floatCoefficients(coefficients(tables.filterB, (int64_t(x.latch) * c.au) >> 23)), f.filterB, inputB, b);
                skewedFloat(bPrev, bLast, b, stream);
            }

            // 6. sine burst: 0.2 full scale added onto the first 2 x pairs samples (65 on a note or close block, else from PTCH)
            {
                uint32_t pairs = 0;
                if(burstWindow(v.burstCounter, lim(mpy(v.flag != 0 ? 0x733333 : c.ptch, 0x49)), pairs))
                    v.sinePointer = walkSine(SineView{tables.sine}, v.sinePointer, c.step, pairs, [&](const uint32_t j, const int32_t word)
                                             { if(j < blockLength) stream[j] = mdvoice::sat(stream[j] + mdvoice::word(word) * mdvoice::word(0x19999a)); });
            }

            // 7. amplitude gate
            gateFloat(v.gain, v.attack, closed ? 0x7f8d50 : c.dec, stream);

            // 8. four-line feedback delay network (a record with flag 2 halves the offsets: dead for HH alone)
            alignas(16) float network[blockLength];
            fdnRunFloat(fdn, region, v.pointer, f.damping, v.flag == 2 ? lim(mpy(c.ptch, 0x400000)) : c.ptch,
                   loopGain(tables.decay, lim(mpy(0x1f4, c.ring))), dampingCoefficient(c.ag), stream, network);

            // 9. trigger click: 8 samples of 0.8 full scale on the trigger block only, through table-A record 127 scaled by 0.8
            {
                WordBlock click{};
                if(v.flag == 0x7fffff) for(size_t i = 0; i < 8; ++i) click[i] = 0x666666;
                clickMixFloat(scaledCoefficients(tables.filterA, 127, 0x666666), v.click, click, network, region, out.data());
                if(kOutputLevel != 1.0f) for(auto& o : out) o *= kOutputLevel;
                v.flag = 0;
            }
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

    private:
        static constexpr pim::cb::Fdn fdn{{249, 73, 117, 133}, 0x7eb852, 0x400000, 0x666666};

        struct Extra
        {
            int32_t reserved38 = 0xccccd;   // y38 written by init, never read
            int32_t latch = 0;              // y3a table-B scale latched while a flag is up
            int32_t kick = 0;               // y3b gain kick
            int32_t kickRatio = 0;          // y3c kick ratio per block
        };

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.clsn;
            case 4: return &m_dsp.ring;
            case 5: return &m_dsp.step;
            case 6: return &m_dsp.ag;
            case 7: return &m_dsp.au;
            case 8: return &m_dsp.br;
            case 9: return &m_dsp.clos;
            case 0x38: return &m_extra.reserved38;
            case 0x3a: return &m_extra.latch;
            case 0x3b: return &m_extra.kick;
            case 0x3c: return &m_extra.kickRatio;
            default: return pim::cb::voiceSlot(const_cast<pim::cb::Voice&>(m_voice), index);
            }
        }

        Raw m_dsp{}, m_cpu{};
        pim::cb::Voice m_voice{};
        pim::cb::FloatVoice m_float{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        Extra m_extra{};
        int m_heldBlocks = 0;
        bool m_landing = false;
        bool m_prepared = false;
    };

    // FNA's default P-I-HH controls: the default knobs through the laws.
    inline PiHhCandidate::Raw defaultPiHhControls(const PiHhCandidate::Tables& tables)
    {
        PiHhCandidate::Raw raw;
        PiHhCandidate::fromKnobs(PiHhCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
