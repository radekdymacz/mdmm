#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaPiArith.h"
#include "fnaPiTables.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fna
{
    // Independent P-I-MT (physical-instrument tom, original id 66) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): integer words of 24 bits, 56-bit accumulators in int64, a limiter on every accumulator-to-word move.
    // It is P-I-BD's architecture with a different exciter and a tunable, scalable body. Per 32-sample block, forever (also
    // while silent), it renders
    //   a pitch envelope (decays 0.992 per block, depth from HARD) that sets the sample-player rate and the modal frequencies,
    //   a 1,676-word EXCITER sample played at that rate with linear interpolation (48-bit pointer),
    //   a one-pole "hammer" low-pass (HAMR),
    //   a three-line scattering delay network whose line lengths follow SIZE ({466,310,232} * (0.2 + 0.8 SIZE) samples), one-pole
    //     loss filters (one coefficient from DAMP and SIZE), a scattering junction whose gain follows DEC, living in the TRACK's
    //     delay memory (pim::DelayRegion, shared with every other P-I machine on the track), and a one-pole high-pass of its output,
    //   eight two-pole modal resonators whose frequency words are blended by TUNE and whose radius-index scales and gains are
    //     blended by the POS word, excited by the hammer output.
    // The output is 4 (hammer + highpass(network)) + sum of the modes, clipped by the voice limiter.
    //
    // The record is the original's: the eight CPU control words y1..y8, the state words y10..y21 and the eight resonator states
    // (y23..y3a). recordWord() exposes them by their original index for tests.
    //
    // Lifecycle (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): init() runs on a MACHINE CHANGE only; it clears the filters and resonators and points the three
    // lines at the track's delay region. UNLIKE P-I-BD it overwrites NO control word (initHoldBlocks = 0: there is no window in
    // which DEC or DAMP differ from the knobs) and it leaves the exciter pointer, the pitch envelope and the delay memory alone.
    // trigger() restarts only the exciter pointer and the pitch envelope (a retrigger rings on).
    //
    // Quirks carried (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): HARD is the live pitch-envelope depth; SIZE moves the line read offsets and, through the
    // CPU, the loss coefficient (the table index (SIZE>>10)+(DAMP>>9)+223 is capped at 255 and entry 255 of the one-pole table is a
    // foreign datum reached by ordinary knobs); the exciter pointer is clamped only after a block (it reads the zero pad past the
    // end); R and C are the family tables, reached over nearly their whole index range.
    //
    // No allocation, no locks, no tables of its own (Tables borrows them; the 6 constant groups UA/UB come with the View).
    class PiMtCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 8;                 // PTCH DEC HARD HAMR TUNE DAMP SIZE POS
        static constexpr uint32_t exciterBase = 0x143691, exciterLength = 1676;
        static constexpr int initHoldBlocks = 0;                     // init overwrites no control word
        static constexpr size_t modeCount = 8;
        static constexpr unsigned recordWordCount = 0x3a;            // y1..y3a
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. exciter: 1,676 words; radius, decay: 512 words each (the family tables); control: the 256-word CPU one-pole
        // table T4 (all 256 words: the loss law reaches index 255); modeFrequency: 16 words, UA[0..7] (TUNE = 0) then UB[0..7].
        struct Tables
        {
            const int32_t* exciter = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decay = nullptr;
            const int32_t* control = nullptr;
            const int32_t* modeFrequency = nullptr;
            [[nodiscard]] bool valid() const { return exciter && radius && decay && control && modeFrequency; }
            static Tables fromView(const PiFnaTables::View& v) { return {v.exciterMt, v.radius, v.decay, v.control, v.modeFrequencyMt}; }
        };

        // The eight control words the CPU writes into the voice record (y1..y8), signed 24-bit. `damp` is not a record word: it
        // is the effective DAMP word (14 bits), kept because the loss coefficient y8 is computed from DAMP and SIZE together, so
        // that setWord() on either of the two recomputes it. It takes no part in operator==.
        struct Raw
        {
            int32_t ptch = 0;   // y1 pitch word base
            int32_t dec = 0;    // y2 decay scale (radius index scale and scattering index)
            int32_t hard = 0;   // y3 pitch-envelope depth word (depth = 0.8 y3 - 0.05)
            int32_t hamr = 0;   // y4 exciter low-pass coefficient
            int32_t tune = 0;   // y5 mode-frequency blend
            int32_t pos = 0;    // y6 mode radius-scale / gain blend (the CPU's knob word 7)
            int32_t size = 0;   // y7 line-length factor word (the CPU's knob word 6)
            int32_t loss = 0;   // y8 line loss low-pass coefficient (from the knob words 5 and 6)
            uint32_t damp = 0;  // the effective DAMP word (knob word 5), not a record word
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && hamr == o.hamr && tune == o.tune && pos == o.pos &&
                       size == o.size && loss == o.loss;
            }
        };

        // The DSP state words, signed 24-bit (pointers are absolute word addresses).
        struct State
        {
            int32_t exciterFraction = 0;                       // y10 pointer fraction
            int32_t exciterPointer = int32_t(exciterBase);     // y11 pointer integer address
            int32_t hammer = 0;                                // y12 exciter low-pass state
            int32_t pitchEnvelope = 0;                         // y13
            std::array<int32_t, 3> writePointer{int32_t(pim::delayRegionAddress(0)), int32_t(pim::delayRegionAddress(0) + 0x200),
                                                int32_t(pim::delayRegionAddress(0) + 0x400)};   // y14..y16
            std::array<int32_t, 3> baseLength{0x1d2, 0x136, 0xe8};   // y17..y19 (466, 310, 232)
            int32_t reserved = 0x7ac083;                       // y1a written by init, never read
            int32_t highpassPole = 0x59999a;                   // y1c output high-pass pole 0.7
            std::array<int32_t, 3> loss{};                     // y1d..y1f loss low-pass states
            int32_t highpass = 0, highpassInput = 0;           // y20, y21
            std::array<pim::ModalState, modeCount> modes{};     // y23 + 3j ..: accumulator high, low, previous output
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        // DEC, TUNE, POS index tables and blends: written as `word << 9` and never negative.
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && validWord(r.dec) && r.dec >= 0 && validWord(r.hard) && validWord(r.hamr) && validWord(r.tune) &&
                   r.tune >= 0 && validWord(r.pos) && r.pos >= 0 && validWord(r.size) && validWord(r.loss);
        }

        // ---- control laws (CPU writer $203ce4; eight effective 14-bit words, nominal word = 128 * knob) ----
        // `tables.control` is the 256-entry one-pole table T4 (original CPU table or FNA's curve): HAMR reads entries 223..254,
        // the loss coefficient 223..255.
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const Tables& tables)
        {
            if(index >= parameterCount || w > 16383 || !tables.control) return false;
            switch(index)
            {
            case 0:   // PTCH: PT(q mod 128) shifted left by 10 or 11 (q bit 7), minus 1000; q = w / 64
            {
                const uint32_t q = w >> 6;
                raw.ptch = int32_t((int64_t(trxArith::pitchCoefficient(q & 127)) << (((q >> 7) & 1) + 10)) - 1000);
                break;
            }
            case 1: raw.dec = int32_t((w << 9) & 0x1fffe00); break;
            case 2: raw.hard = int32_t((w << 7) + 0x80000); break;
            case 3: raw.hamr = tables.control[223 + (w >> 9)]; break;
            case 4: raw.tune = int32_t((w << 9) & 0x1fffe00); break;
            case 5: raw.damp = w; raw.loss = lossCoefficient(raw, tables); break;
            case 6: raw.size = int32_t(w << 9); raw.loss = lossCoefficient(raw, tables); break;
            default: raw.pos = int32_t((w << 9) & 0x1fffe00); break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const Tables& tables)
        {
            if(!tables.control) return false;
            for(const auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], tables);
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

        // A pooled voice's semitone ratio scales the pitch word (the exciter rate and the modal frequencies follow it).
        static Raw pitched(Raw raw, const double ratio)
        {
            if(ratio == 1.0) return raw;
            raw.ptch = int32_t(std::clamp(std::floor(double(raw.ptch) * ratio + 0.5), 0.0, 8388607.0));
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_dsp = m_cpu = {};
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // The CPU's control upload: all eight words reach the DSP at once (no init overwrites any of them).
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = m_dsp = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`: clears the filters and the resonators, points the three lines at the track's
        // delay region. No control word, the exciter pointer, the pitch envelope or the delay memory is touched. Exactly the
        // original routine.
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            auto& s = m_state;
            m_float = {};
            s.hammer = 0;
            s.loss = {};
            s.highpass = s.highpassInput = 0;
            s.modes = {};
            const uint32_t base = pim::delayRegionAddress(track);
            s.writePointer = {int32_t(base), int32_t(base + 0x200), int32_t(base + 0x400)};
            s.baseLength = {0x1d2, 0x136, 0xe8};
            s.reserved = 0x7ac083;
            s.highpassPole = 0x59999a;
            return true;
        }
        // init() plus the CPU upload that follows it. Nothing is held: the init overwrites no control word.
        bool initMachine(const size_t track) { return init(track); }
        // Trigger: restarts only the exciter and the pitch envelope. The resonators, the filters and the delay lines keep ringing.
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state.exciterFraction = 0;
            m_state.exciterPointer = int32_t(exciterBase);
            m_state.pitchEnvelope = 0x7fffac;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        [[nodiscard]] int heldBlocks() const { return 0; }

        // The record by its original word index (1..0x3a); 0 when the index is not a word of this machine. Test seam.
        [[nodiscard]] int32_t recordWord(const unsigned index) const
        {
            const int32_t* word = slot(index);
            return word ? *word : 0;
        }
        // Writes a record word (a test seam). Rejects words outside 24 bits.
        bool setRecordWord(const unsigned index, const int32_t value)
        {
            int32_t* word = slot(index);
            // the pointer fraction and the low word of a resonator accumulator are raw and unsigned (0 .. 0xffffff); every other
            // word is signed
            const bool lowWord = index == 0x10 || (index >= 0x23 && (index - 0x23) % 3 == 1);
            if(!m_prepared || !word || !(validWord(value) || (lowWord && value >= 0 && value <= 0xffffff))) return false;
            *word = value;
            return true;
        }
        void releaseHold() {}

        // Renders the next 32 output words into `out`, reading and writing the track's delay region. Returns false (state, delay
        // memory and output untouched) when unprepared or when a table or the region is missing.
        bool processWords(const Tables& tables, pim::DelayRegion& region, WordBlock& out)
        {
            using namespace pim;
            if(!m_prepared || !tables.valid() || !region.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_dsp;

            // 1. pitch envelope: depth from HARD; pitch word P (the mode frequencies scale with it) and the exciter's 48-bit step
            const int32_t depth = lim(wrap56(mpy(c.hard, 0x333333) - up24(0x66666)));
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, depth, 0x7ef9db, 22);

            // 2. the exciter sample at that rate (it may read up to 128 words of the zero pad past its end within a block)
            WordBlock excitation{};
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSample(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 3. scattering coefficient c from DEC (decay per 128 samples) and k = c / sqrt 2
            const int32_t coupling = tables.decay[clampIndex(lim(mpy(0x1ff, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));

            // 4. hammer low-pass (HAMR), then the three line reads (delay lengths follow SIZE) through the loss low-pass
            WordBlock hammer{};
            leakyOnePole(s.hammer, c.hamr, excitation, hammer);
            const int32_t sizeFactor = lim(wrap56(mpy(c.size, 0x666666) + up24(0x19999a)));
            std::array<WordBlock, lineCount> loss{};
            for(size_t line = 0; line < lineCount; ++line)
            {
                const int32_t offset = lim(mpy(sizeFactor, s.baseLength[line]));
                uint32_t read = moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, -offset);
                WordBlock delayed{};
                for(size_t n = 0; n < blockLength; ++n) { delayed[n] = region.at(read); read = moduloAdd(read, 1); }
                leakyOnePole(s.loss[line], c.loss, delayed, loss[line]);
            }

            // 5. scattering junction, written back at the write pointers (which advance 32 words)
            {
                constexpr int32_t injection = 0x28f5c3;
                uint32_t write1 = uint32_t(s.writePointer[0]) & 0xffffff, write2 = uint32_t(s.writePointer[1]) & 0xffffff,
                         write3 = uint32_t(s.writePointer[2]) & 0xffffff;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int64_t drive = mpy(hammer[n], injection);
                    region.at(write3) = lim(drive + mpy(coupling, loss[0][n]));
                    region.at(write2) = lim(drive + mpy(half, loss[1][n]) + mpy(half, loss[2][n]));
                    region.at(write1) = lim(drive - mpy(half, loss[1][n]) + mpy(half, loss[2][n]));
                    write1 = moduloAdd(write1, 1); write2 = moduloAdd(write2, 1); write3 = moduloAdd(write3, 1);
                }
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
            }

            // 6. one-pole high-pass of the network output u = L1 - L2 + L3; bus = 4 (hammer + high-pass output of the previous sample)
            WordBlock bus{};
            {
                int64_t acc = up24(s.highpass);
                int32_t previousInput = s.highpassInput;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int32_t input = lim(up24(loss[2][n]) - up24(loss[1][n]) + up24(loss[0][n]));
                    const int32_t filtered = lim(acc);
                    acc = wrap56(mpy(s.highpassPole, filtered) - mpy(0x400000, previousInput));
                    bus[n] = lim(wrap56((up24(hammer[n]) + up24(filtered)) * 4));
                    acc = wrap56(acc + mpy(0x400000, input));
                    previousInput = input;
                }
                s.highpassInput = previousInput;
                s.highpass = lim(acc);
            }

            // 7. eight modal resonators driven by the hammer, added into the bus; frequency by TUNE, radius scale and gain by POS
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t frequency = blend(c.tune, tables.modeFrequency[j], tables.modeFrequency[modeCount + j]);
                const int32_t scale = blend(c.pos, radiusScaleLow[j], radiusScaleHigh[j]);
                const int32_t gain = blend(c.pos, gainLow[j], gainHigh[j]);
                const int32_t w = lim(mpy(frequency, pitch.word));
                const int32_t radius = tables.radius[clampIndex(lim(mpy(scale, c.dec)))];
                modalRun(modalCoefficients(radius, taylorCosine(w), gain), s.modes[j], hammer, bus);
            }
            out = bus;
            region.writeY20(scratch20);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (pitch envelope, exciter pointer, size, blends, coefficient words)
        // stays integer per block, the audio runs in float (fnaMdVoiceFloat.h); Exact renders processWords, the oracle.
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
            using mdvoice::word;
            using mdvoice::sat;
            if(!m_prepared || !tables.valid() || !region.valid()) return false;
            auto& s = m_state;
            auto& f = m_float;
            const Raw& c = m_dsp;

            // 1. pitch envelope and the exciter (exact pointer, float interpolation)
            const int32_t depth = lim(wrap56(mpy(c.hard, 0x333333) - up24(0x66666)));
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, depth, 0x7ef9db, 22);
            alignas(16) float excitation[blockLength];
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSampleFloat(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 2. coupling from DEC (integer control)
            const int32_t coupling = tables.decay[clampIndex(lim(mpy(0x1ff, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));

            // 3. hammer low-pass, the three line reads (lengths follow SIZE) through the loss low-pass
            alignas(16) float hammer[blockLength];
            alignas(16) float loss[lineCount][blockLength];
            mdvoice::leaky(f.hammer, word(c.hamr), excitation, hammer);
            const int32_t sizeFactor = lim(wrap56(mpy(c.size, 0x666666) + up24(0x19999a)));
            for(size_t line = 0; line < lineCount; ++line)
            {
                const int32_t offset = lim(mpy(sizeFactor, s.baseLength[line]));
                alignas(16) float delayed[blockLength];
                readLine(region, moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, -offset), delayed);
                mdvoice::leaky(f.loss[line], word(c.loss), delayed, loss[line]);
            }

            // 4. scattering junction, written back as words
            {
                const float injection = word(0x28f5c3), h = word(half), cp = word(coupling);
                int32_t line1[blockLength], line2[blockLength], line3[blockLength];
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float drive = hammer[n] * injection;
                    line3[n] = mdvoice::toWord(sat(drive + cp * loss[0][n]));
                    line2[n] = mdvoice::toWord(sat(drive + h * (loss[1][n] + loss[2][n])));
                    line1[n] = mdvoice::toWord(sat(drive + h * (loss[2][n] - loss[1][n])));
                }
                const uint32_t write1 = writeLine(region, uint32_t(s.writePointer[0]) & 0xffffff, line1);
                const uint32_t write2 = writeLine(region, uint32_t(s.writePointer[1]) & 0xffffff, line2);
                const uint32_t write3 = writeLine(region, uint32_t(s.writePointer[2]) & 0xffffff, line3);
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
            }

            // 5. one-pole high-pass of u = L1 - L2 + L3; bus = 4 (hammer + high-pass output of the previous sample)
            alignas(16) float bus[blockLength];
            {
                const float pole = word(s.highpassPole);
                float acc = f.highpass, previousInput = f.highpassInput;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float input = sat(loss[2][n] - loss[1][n] + loss[0][n]);
                    const float filtered = sat(acc);
                    acc = pole * filtered - 0.5f * previousInput + 0.5f * input;
                    bus[n] = sat(4.0f * (hammer[n] + filtered));
                    previousInput = input;
                }
                mdvoice::flush(acc);
                f.highpassInput = previousInput;
                f.highpass = sat(acc);
            }

            // 6. eight modal resonators driven by the hammer; frequency by TUNE, radius scale and gain by POS (integer blends per block)
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t frequency = blend(c.tune, tables.modeFrequency[j], tables.modeFrequency[modeCount + j]);
                const int32_t scale = blend(c.pos, radiusScaleLow[j], radiusScaleHigh[j]);
                const int32_t gain = blend(c.pos, gainLow[j], gainHigh[j]);
                const int32_t w = lim(mpy(frequency, pitch.word));
                const int32_t radius = tables.radius[clampIndex(lim(mpy(scale, c.dec)))];
                const auto m = modalCoefficients(radius, taylorCosine(w), gain);
                f.modes.a[j] = 1.0 + mdvoice::wordD(m.c1);
                f.modes.c0[j] = mdvoice::wordD(m.c0);
                f.modes.c2[j] = mdvoice::wordD(m.c2);
            }
            f.modes.run(hammer, bus);
            for(size_t n = 0; n < blockLength; ++n) out[n] = sat(bus[n]) * kOutputLevel;
            region.writeY20(scratch20);
            return true;
        }

    private:
        static int clampIndex(const int32_t index) { return index < 0 ? 0 : index > 511 ? 511 : int(index); }

        // The convex mix of two table words by a 23-bit fraction p: lim(mpy(0x7fffff - p, a) + mpy(p, b)) (a, b integers or
        // fractions).
        static int32_t blend(const int32_t p, const int32_t a, const int32_t b)
        {
            using namespace pim;
            return lim(wrap56(mpy(lim(up24(0x7fffff) - up24(p)), a) + mpy(p, b)));
        }
        // The loss coefficient: T4[min(255, (SIZE word >> 10) + (DAMP word >> 9) + 223)]. The SIZE word is recovered from the
        // record word y7 = word << 9.
        static int32_t lossCoefficient(const Raw& raw, const Tables& tables)
        {
            const uint32_t sizeWord = uint32_t(raw.size) >> 9;
            return tables.control[std::min<uint32_t>(255, (sizeWord >> 10) + (raw.damp >> 9) + 0xdf)];
        }

        // Closed forms (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): radius-index scales (integers) at POS = 0 / maximum, and the gains round(2^23 h) with
        // h = -0.09 -0.03 -0.02 -0.01 -0.006 -0.005 -0.003 -0.001 (POS 0) and -0.09 -0.07 -0.03 -0.02 -0.01 -0.007 -0.006 -0.003
        // (POS maximum).
        static constexpr std::array<int32_t, modeCount> radiusScaleLow{256, 256, 511, 511, 128, 128, 200, 128};
        static constexpr std::array<int32_t, modeCount> radiusScaleHigh{511, 450, 400, 350, 300, 250, 200, 128};
        static constexpr std::array<int32_t, modeCount> gainLow{-754975, -251658, -167772, -83886, -50332, -41943, -25166, -8389};
        static constexpr std::array<int32_t, modeCount> gainHigh{-754975, -587203, -251658, -167772, -83886, -58720, -50332, -25166};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.hamr;
            case 5: return &m_dsp.tune;
            case 6: return &m_dsp.pos;
            case 7: return &m_dsp.size;
            case 8: return &m_dsp.loss;
            case 0x10: return &m_state.exciterFraction;
            case 0x11: return &m_state.exciterPointer;
            case 0x12: return &m_state.hammer;
            case 0x13: return &m_state.pitchEnvelope;
            case 0x14: case 0x15: case 0x16: return &m_state.writePointer[index - 0x14];
            case 0x17: case 0x18: case 0x19: return &m_state.baseLength[index - 0x17];
            case 0x1a: return &m_state.reserved;
            case 0x1c: return &m_state.highpassPole;
            case 0x1d: case 0x1e: case 0x1f: return &m_state.loss[index - 0x1d];
            case 0x20: return &m_state.highpass;
            case 0x21: return &m_state.highpassInput;
            default:
                if(index >= 0x23 && index <= 0x3a)
                {
                    const auto& mode = m_state.modes[(index - 0x23) / 3];
                    switch((index - 0x23) % 3)
                    {
                    case 0: return &mode.accumulatorHigh;
                    case 1: return &mode.accumulatorLow;
                    default: return &mode.previous;
                    }
                }
                return nullptr;
            }
        }

        // The float path's audio state (the control state stays in m_state).
        struct FloatState
        {
            float hammer = 0, highpass = 0, highpassInput = 0;
            std::array<float, 3> loss{};
            mdvoice::ModalBank<modeCount> modes{};
        };
        Raw m_dsp{}, m_cpu{};
        State m_state{};
        FloatState m_float{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    // FNA's default P-I-MT controls: the default knobs through the given tables.
    inline PiMtCandidate::Raw defaultPiMtControls(const PiMtCandidate::Tables& tables)
    {
        PiMtCandidate::Raw raw;
        PiMtCandidate::fromKnobs(PiMtCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
