#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaPiArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fna
{
    // Independent P-I-BD (physical-instrument bass drum, original id 64) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): integer words of 24 bits, 56-bit accumulators in int64, a limiter on every accumulator-to-word move.
    // Per 32-sample block, forever (also while silent), it renders
    //   a pitch envelope (decays 0.97 per block) that sets the sample-player rate and the modal frequencies,
    //   a 1,480-word EXCITER sample played at that rate with linear interpolation (48-bit pointer),
    //   a one-pole "hammer" low-pass (HAMR),
    //   a three-line feedback delay network (fixed delays 245 / 257 / 331 samples, one-pole loss filters (DAMP), a scattering
    //     junction whose gain follows DEC) whose lines are the TRACK's delay memory (pim::DelayRegion, shared with every other
    //     P-I machine on the track), and a one-pole high-pass of its output,
    //   eight two-pole modal resonators (frequencies pitch * n_j, T60 from DEC per mode) excited by the hammer output.
    // The output is 4 (hammer + highpass(network)) + sum of the modes, clipped by the voice limiter.
    //
    // The record is the original's: the six CPU control words y1..y6, the state words y10..y21 and the eight resonator states
    // (y22..y39). recordWord() exposes them by their original index for tests. HARD (y3) is written by the CPU and never read.
    //
    // Lifecycle (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): init() runs on a MACHINE CHANGE only; it clears the filters and resonators, sets the line
    // pointers of the track, overwrites DEC and DAMP with defaults and does NOT touch the exciter pointer, the pitch envelope
    // or the delay memory. trigger() restarts only the exciter pointer and the pitch envelope (a retrigger rings on). The CPU
    // writes the control words again about 378 samples (12 blocks) after an init; initMachine() models that landing, so the
    // first 12 blocks after a machine change run with the init DEC and DAMP whatever the knobs say.
    //
    // No allocation, no locks, no tables of its own (Tables borrows them).
    class PiBdCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 6;                 // PTCH DEC HARD HAMR TENS DAMP
        static constexpr uint32_t exciterBase = 0x142291, exciterLength = 1480;
        static constexpr int initHoldBlocks = 12;                    // CPU control upload lands 378 samples after an init
        static constexpr size_t modeCount = 8;
        static constexpr unsigned recordWordCount = 0x39;            // y1..y39
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. exciter: 1,480 words; radius, decay: 512 words each (the family tables).
        struct Tables
        {
            const int32_t* exciter = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decay = nullptr;
            [[nodiscard]] bool valid() const { return exciter && radius && decay; }
        };

        // The six control words the CPU writes into the voice record (y1..y6), signed 24-bit.
        struct Raw
        {
            int32_t ptch = 0;   // y1 pitch word base
            int32_t dec = 0;    // y2 decay index scale
            int32_t hard = 0;   // y3 written, never read by the DSP
            int32_t hamr = 0;   // y4 exciter low-pass coefficient
            int32_t tens = 0;   // y5 pitch-envelope depth
            int32_t damp = 0;   // y6 delay-line loss low-pass coefficient
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && hamr == o.hamr && tens == o.tens && damp == o.damp;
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
            std::array<int32_t, 3> readOffset{0x10b, 0xff, 0xb5};   // y17..y19 (512 - offset = the delays 245, 257, 331)
            int32_t reserved = 0x7ac083;                       // y1a written by init, never read
            int32_t highpassPole = 0x59999a;                   // y1c output high-pass pole 0.7
            std::array<int32_t, 3> loss{};                     // y1d..y1f loss low-pass states
            int32_t highpass = 0, highpassInput = 0;           // y20, y21
            std::array<pim::ModalState, modeCount> modes{};     // y22 + 3j ..: accumulator high, low, previous output
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        // DEC indexes the tables: it is written as `word << 9` and never negative.
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && validWord(r.dec) && r.dec >= 0 && validWord(r.hard) && validWord(r.hamr) && validWord(r.tens) &&
                   validWord(r.damp);
        }

        // ---- control laws (CPU writer $203b7a; six effective 14-bit words, nominal word = 128 * knob) ----
        // `control` is the 256-entry one-pole table T4 (original CPU table or FNA's curve): HAMR reads entries 223..254, DAMP 0..255.
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const int32_t* control)
        {
            if(index >= parameterCount || w > 16383) return false;
            switch(index)
            {
            case 0:   // PTCH: PT(q mod 128) shifted left by 10 or 11 (q bit 7), minus 1000; q = w / 64
            {
                const uint32_t q = w >> 6;
                raw.ptch = int32_t((int64_t(trxArith::pitchCoefficient(q & 127)) << (((q >> 7) & 1) + 10)) - 1000);
                break;
            }
            case 1: raw.dec = int32_t(w << 9); break;
            case 2: raw.hard = int32_t((w << 7) + 0x80000); break;
            case 3: raw.hamr = control[223 + (w >> 9)]; break;
            case 4: raw.tens = int32_t(w << 9); break;
            default: raw.damp = control[w >> 6]; break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const int32_t* control)
        {
            for(const auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], control);
            out = next;
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, const int32_t* control)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, control);
        }
        // FNA's defaults (not recovered): every knob at 64.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64, 64, 64}; }

        // ---- lifecycle ----
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_dsp = m_cpu = {};
            m_heldBlocks = 0;
            m_landing = false;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // The CPU's control upload. HARD, DEC and DAMP are what an init overwrites: while the upload that follows an init is
        // still to come (initMachine) they wait for it; every other time all six words reach the DSP at once.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = raw;
            m_dsp.ptch = raw.ptch; m_dsp.hamr = raw.hamr; m_dsp.tens = raw.tens;
            if(m_heldBlocks == 0 && !m_landing) { m_dsp.dec = raw.dec; m_dsp.hard = raw.hard; m_dsp.damp = raw.damp; }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`: clears HARD, the filters and the resonators, points the three lines at the
        // track's delay region, writes the defaults of DEC and DAMP. The exciter pointer, the pitch envelope and the delay memory
        // are left alone. Exactly the original routine (no CPU upload follows by itself).
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            auto& s = m_state;
            m_dsp.hard = 0;
            s.hammer = 0;
            s.loss = {};
            s.highpass = s.highpassInput = 0;
            s.modes = {};
            m_float = {};
            const uint32_t base = pim::delayRegionAddress(track);
            s.writePointer = {int32_t(base), int32_t(base + 0x200), int32_t(base + 0x400)};
            s.readOffset = {0x10b, 0xff, 0xb5};
            s.reserved = 0x7ac083;
            s.highpassPole = 0x59999a;
            m_dsp.dec = 0x7fdf3b;
            m_dsp.damp = 0x733333;
            return true;
        }
        // init() plus the CPU upload that follows it 378 samples later: DEC, HARD and DAMP stay at the init values for
        // initHoldBlocks blocks, then take the CPU's words.
        bool initMachine(const size_t track)
        {
            if(!init(track)) return false;
            m_heldBlocks = initHoldBlocks;
            m_landing = false;
            return true;
        }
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

        // Renders the next 32 output words into `out`, reading and writing the track's delay region. Returns false (state, delay
        // memory and output untouched) when unprepared or when a table or the region is missing.
        bool processWords(const Tables& tables, pim::DelayRegion& region, WordBlock& out)
        {
            using namespace pim;
            if(!m_prepared || !tables.valid() || !region.valid()) return false;
            if(m_landing) { m_dsp.dec = m_cpu.dec; m_dsp.hard = m_cpu.hard; m_dsp.damp = m_cpu.damp; m_landing = false; }
            auto& s = m_state;
            const Raw& c = m_dsp;

            // 1. pitch envelope: pitch word P (the mode frequencies scale with it) and the exciter's 48-bit step
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, c.tens, 0x7c28f6, 22);

            // 2. the exciter sample at that rate (it may read up to 66 words of the zero pad past its end within a block)
            WordBlock excitation{};
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSample(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 3. scattering coefficient c from DEC (decay per 128 samples) and k = c / sqrt 2
            const int32_t coupling = tables.decay[clampIndex(highWord(mpy(0x42, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));

            // 4. hammer low-pass (HAMR), then the three line reads (delays fixed) through the loss low-pass (DAMP)
            WordBlock hammer{};
            leakyOnePole(s.hammer, c.hamr, excitation, hammer);
            std::array<WordBlock, lineCount> loss{};
            for(size_t line = 0; line < lineCount; ++line)
            {
                uint32_t read = moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]);
                WordBlock delayed{};
                for(size_t n = 0; n < blockLength; ++n) { delayed[n] = region.at(read); read = moduloAdd(read, 1); }
                leakyOnePole(s.loss[line], c.damp, delayed, loss[line]);
            }

            // 5. scattering junction, written back at the write pointers (which advance 32 words)
            {
                constexpr int32_t injection = 0x51eb8;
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

            // 7. eight modal resonators driven by the hammer, added into the bus
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], pitch.word));
                const int32_t radius = tables.radius[clampIndex(highWord(mpy(modeRadiusScale[j], c.dec)))];
                modalRun(modalCoefficients(radius, taylorCosine(w), modeGain[j]), s.modes[j], hammer, bus);
            }
            out = bus;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            region.writeY20(scratch20);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (pitch envelope, exciter pointer, coefficient words) stays integer
        // per block, the audio runs in float (fnaMdVoiceFloat.h); Exact renders processWords, the oracle.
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
            if(m_landing) { m_dsp.dec = m_cpu.dec; m_dsp.hard = m_cpu.hard; m_dsp.damp = m_cpu.damp; m_landing = false; }
            auto& s = m_state;
            auto& f = m_float;
            const Raw& c = m_dsp;

            // 1. pitch envelope and the exciter (exact pointer, float interpolation)
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, c.tens, 0x7c28f6, 22);
            alignas(16) float excitation[blockLength];
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSampleFloat(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 2. coupling from DEC (integer control)
            const int32_t coupling = tables.decay[clampIndex(highWord(mpy(0x42, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));

            // 3. hammer low-pass, the three line reads through the loss low-pass
            alignas(16) float hammer[blockLength];
            alignas(16) float loss[lineCount][blockLength];
            mdvoice::leaky(f.hammer, word(c.hamr), excitation, hammer);
            for(size_t line = 0; line < lineCount; ++line)
            {
                alignas(16) float delayed[blockLength];
                readLine(region, moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]), delayed);
                mdvoice::leaky(f.loss[line], word(c.damp), delayed, loss[line]);
            }

            // 4. scattering junction, written back as words
            {
                const float injection = word(0x51eb8), h = word(half), cp = word(coupling);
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

            // 6. eight modal resonators driven by the hammer, coefficients from the integer control words
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], pitch.word));
                const int32_t radius = tables.radius[clampIndex(highWord(mpy(modeRadiusScale[j], c.dec)))];
                const auto m = modalCoefficients(radius, taylorCosine(w), modeGain[j]);
                f.modes.a[j] = 1.0 + mdvoice::wordD(m.c1);
                f.modes.c0[j] = mdvoice::wordD(m.c0);
                f.modes.c2[j] = mdvoice::wordD(m.c2);
            }
            f.modes.run(hammer, bus);
            for(size_t n = 0; n < blockLength; ++n) out[n] = sat(bus[n]) * kOutputLevel;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            region.writeY20(scratch20);
            return true;
        }

    private:
        static int clampIndex(const int32_t index) { return index < 0 ? 0 : index > 511 ? 511 : int(index); }

        // Closed forms (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): frequency word round(2^23 sqrt2 2 pi n_j / 44100) for n = 57 91 125 162 216 250 297 330,
        // radius-index scales, and the gains round(2^23 h_j) for h = -0.5 -0.999 -0.006 -0.02 -0.006 x4.
        static constexpr std::array<int32_t, modeCount> modeFrequency{96343, 153811, 211279, 273817, 365090, 422558, 501999, 557776};
        static constexpr std::array<int32_t, modeCount> modeRadiusScale{511, 80, 43, 57, 511, 511, 511, 511};
        static constexpr std::array<int32_t, modeCount> modeGain{-4194304, -8380219, -50332, -167772, -50332, -50332, -50332, -50332};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.hamr;
            case 5: return &m_dsp.tens;
            case 6: return &m_dsp.damp;
            case 0x10: return &m_state.exciterFraction;
            case 0x11: return &m_state.exciterPointer;
            case 0x12: return &m_state.hammer;
            case 0x13: return &m_state.pitchEnvelope;
            case 0x14: case 0x15: case 0x16: return &m_state.writePointer[index - 0x14];
            case 0x17: case 0x18: case 0x19: return &m_state.readOffset[index - 0x17];
            case 0x1a: return &m_state.reserved;
            case 0x1c: return &m_state.highpassPole;
            case 0x1d: case 0x1e: case 0x1f: return &m_state.loss[index - 0x1d];
            case 0x20: return &m_state.highpass;
            case 0x21: return &m_state.highpassInput;
            default:
                if(index >= 0x22 && index <= 0x39)
                {
                    const auto& mode = m_state.modes[(index - 0x22) / 3];
                    switch((index - 0x22) % 3)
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
        int m_heldBlocks = 0;
        bool m_landing = false;
        bool m_prepared = false;
    };

    // FNA's default P-I-BD controls: the default knobs through the given one-pole table.
    inline PiBdCandidate::Raw defaultPiBdControls(const int32_t* control)
    {
        PiBdCandidate::Raw raw;
        PiBdCandidate::fromKnobs(PiBdCandidate::defaultKnobs(), raw, control);
        return raw;
    }
}
