#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaPiArith.h"
#include "fnaPiTables.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fna
{
    // Independent P-I-ML (physical-instrument low tom, original id 67) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): integer words of 24 bits, 56-bit accumulators in int64, a limiter on every accumulator-to-word move.
    // Per 32-sample block, forever (also while silent), it renders
    //   a pitch envelope (decays per block by TENS) that sets the sample-player rate and the modal frequencies,
    //   a 2,681-word EXCITER sample played at that rate with linear interpolation (48-bit pointer), times the HARD gain,
    //   a one-pole "hammer" low-pass (fixed coefficient 0.99999),
    //   eight two-pole modal resonators (frequencies pitch * n_j, ONE common radius from DEC, gains scaled by HARD) driven by the hammer,
    //   a "click bus" that, as built, carries only the first exciter sample of each block (the original's bus high-pass reads its input
    //     through a post-incremented pointer and overwrites it), with the modes added into it,
    // and the output is the bus times the block amplitude envelope of the PREVIOUS block (decays by DEC per block, half scale).
    //
    // ML does not use the track's delay memory at all: init computes three line pointers that nothing reads (they are kept in the
    // record, exactly, because the record is compared against the original), and the DelayRegion passed to processWords is never
    // touched. The record is the original's: the CPU words y1..y7, the state words y8..y1e and the eight resonator states
    // (y21..y38). recordWord() exposes them by their original index for tests.
    //
    // Lifecycle (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): init() runs on a MACHINE CHANGE only; it clears HARD (y3 only: DEC, TENS and the rest of the CPU
    // words keep their values), the hammer, the click-bus state and the resonators, writes the constants y8 and y9 and the dead line
    // pointers, and does NOT touch the exciter pointer, the pitch or amplitude envelopes or the dead decays. trigger() restarts the
    // exciter, the pitch envelope and re-arms the amplitude envelope; hammer and modes keep ringing (a retrigger is additive).
    // The CPU writes y3 again about 377 samples (12 blocks) after an init; initMachine() models that landing, so the first 12 blocks
    // after a machine change run with HARD = 0 (the exciter drive is zero, the modes are not excited) whatever the knobs say.
    //
    // No allocation, no locks, no tables of its own (Tables borrows them).
    class PiMlCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 4;                 // PTCH DEC HARD TENS
        static constexpr uint32_t exciterBase = 0x143f50, exciterLength = 2681;
        static constexpr int initHoldBlocks = 12;                    // the CPU's HARD upload lands 377 samples after an init
        static constexpr size_t modeCount = 8;
        static constexpr unsigned recordWordCount = 0x38;            // y1..y38
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. exciter: 2,681 words; radius: 512 words (the family table R); decayLong: DT[692..919], 228 words, of which the
        // CPU laws read DT[792..919] (DEC) and DT[812..875] (TENS).
        struct Tables
        {
            const int32_t* exciter = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decayLong = nullptr;
            [[nodiscard]] bool valid() const { return exciter && radius && decayLong; }
            static Tables fromView(const PiFnaTables::View& view) { return {view.exciterMl, view.radius, view.decayLong}; }
        };

        // The seven control words the CPU writes into the voice record (y1..y7), signed 24-bit.
        struct Raw
        {
            int32_t ptch = 0;       // y1 pitch word base
            int32_t dec = 0;        // y2 amplitude-envelope factor per block (DT table)
            int32_t hard = 0;       // y3 exciter gain (an init clears it until the CPU's next upload)
            int32_t radius = 0;     // y4 radius-index scale (DEC)
            int32_t tens = 0;       // y5 pitch-envelope depth
            int32_t tensDecay = 0;  // y6 pitch-envelope decay per block
            int32_t gain = 0;       // y7 mode-gain scale (= y3)
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && radius == o.radius && tens == o.tens && tensDecay == o.tensDecay &&
                       gain == o.gain;
            }
        };

        // The DSP state words, signed 24-bit (pointers are absolute word addresses).
        struct State
        {
            int32_t hammerCoefficient = 0x7fffac;                 // y8 constant written by init
            int32_t radiusScale = 0x7fdf3b;                       // y9 constant written by init
            int32_t amplitude = 0;                                // ya amplitude envelope
            int32_t exciterFraction = 0;                          // yb pointer fraction
            int32_t exciterPointer = int32_t(exciterBase);        // yc pointer integer address
            int32_t hammer = 0;                                   // yd hammer low-pass state
            int32_t pitchEnvelope = 0;                            // ye
            std::array<int32_t, 3> linePointer{int32_t(pim::delayRegionAddress(0)), int32_t(pim::delayRegionAddress(0) + 0x200),
                                               int32_t(pim::delayRegionAddress(0) + 0x400)};   // yf..y11, never read
            std::array<int32_t, 3> constants{0x7f, 0x5f, 0x3f};   // y12..y14 written by init, never read
            std::array<int32_t, 3> cleared{};                     // y15..y17 cleared by init, never used
            int32_t clickState = 0;                               // y18 click-bus state
            int32_t clickInput = 0;                               // y19 click-bus previous input
            int32_t reserved0 = 0xa, reserved1 = 1;               // y1a, y1b written by init, never read
            std::array<int32_t, 3> dead{};                        // y1c..y1e free decays, never read
            std::array<pim::ModalState, modeCount> modes{};       // y21 + 3j ..: accumulator high, low, previous output
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        // The writer's words only: the pitch, the radius index and the envelope depth/decay are never negative (a negative exciter
        // step would read the memory below the sample, which the original fills with other tables).
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && r.ptch >= 0 && validWord(r.dec) && validWord(r.hard) && validWord(r.radius) && r.radius >= 0 &&
                   validWord(r.tens) && r.tens >= 0 && validWord(r.tensDecay) && r.tensDecay >= 0 && validWord(r.gain);
        }

        // ---- control laws (CPU writer $203dc8; four effective 14-bit words, nominal word = 128 * knob; the other four are ignored) ----
        // DT is the CPU decay table: DEC reads DT[792 + (w >> 7)], TENS DT[812 + ((w - 0x2000) >> 7)]; `decayLong` holds DT[692..919].
        static constexpr size_t decayFirst = PiFnaTables::decayLongFirst;
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const Tables& tables)
        {
            if(index >= parameterCount || w > 16383 || !tables.valid()) return false;
            switch(index)
            {
            case 0:   // PTCH: PT(q mod 128) shifted left by 10 or 11 (q bit 7), minus 1000; q = w / 64
            {
                const uint32_t q = w >> 6;
                raw.ptch = int32_t((int64_t(trxArith::pitchCoefficient(q & 127)) << (((q >> 7) & 1) + 10)) - 1000);
                break;
            }
            case 1:   // DEC: amplitude-envelope factor and the radius-index scale
                raw.dec = tables.decayLong[792 - decayFirst + (w >> 7)];
                raw.radius = int32_t(w << 9);
                break;
            case 2:   // HARD: exciter gain and mode-gain scale
                raw.hard = raw.gain = int32_t(w * 400 + 1000000);
                break;
            default:  // TENS: depth ramps to 2x over the lower half, then the decay slows
                if(w <= 0x1fff) { raw.tens = int32_t(w << 9); raw.tensDecay = tables.decayLong[812 - decayFirst]; }
                else { raw.tens = 0x400200; raw.tensDecay = tables.decayLong[812 - decayFirst + ((w - 0x2000) >> 7)]; }
                break;
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const Tables& tables)
        {
            if(!tables.valid()) return false;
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
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64}; }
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
            m_heldBlocks = 0;
            m_landing = false;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // The CPU's control upload. HARD (y3) is what an init clears: while the upload that follows an init is still to come
        // (initMachine) it waits for it; every other word, and every other time, reaches the DSP at once.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = raw;
            const int32_t held = m_dsp.hard;
            m_dsp = raw;
            if(m_heldBlocks > 0 || m_landing) m_dsp.hard = held;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`: clears HARD, the hammer, the click-bus state and the resonators, writes the
        // constants and the (unused) line pointers of the track. The exciter pointer, the envelopes, the dead decays and every
        // other control word are left alone. Exactly the original routine (no CPU upload follows by itself).
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            auto& s = m_state;
            m_dsp.hard = 0;
            s.hammer = 0;
            s.cleared = {};
            s.clickState = s.clickInput = 0;
            s.modes = {};
            m_float = {};
            s.hammerCoefficient = 0x7fffac;
            s.radiusScale = 0x7fdf3b;
            const uint32_t base = pim::delayRegionAddress(track);
            s.linePointer = {int32_t(base), int32_t(base + 0x200), int32_t(base + 0x400)};
            s.constants = {0x7f, 0x5f, 0x3f};
            s.reserved0 = 0xa;
            s.reserved1 = 1;
            return true;
        }
        // init() plus the CPU upload that follows it 377 samples later: HARD stays cleared for initHoldBlocks blocks, then takes
        // the CPU's word.
        bool initMachine(const size_t track)
        {
            if(!init(track)) return false;
            m_heldBlocks = initHoldBlocks;
            m_landing = false;
            return true;
        }
        // Trigger: restarts the exciter and the pitch envelope and re-arms the amplitude envelope (and the dead decays y1c, y1d).
        // The hammer and the resonators keep ringing: a retrigger adds to the body.
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.exciterFraction = 0;
            s.exciterPointer = int32_t(exciterBase);
            s.pitchEnvelope = s.amplitude = s.dead[0] = 0x7fffac;
            s.dead[1] = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        [[nodiscard]] int heldBlocks() const { return m_heldBlocks; }

        // The record by its original word index (1..0x38); 0 when the index is not a word of this machine. Test seam.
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
        // True for the original word indices this machine owns (1..0x1e and 0x21..0x38).
        static bool hasRecordWord(const unsigned index) { return (index >= 1 && index <= 0x1e) || (index >= 0x21 && index <= 0x38); }
        // Drops any pending init hold (a test seam for the exact record replays).
        void releaseHold() { m_heldBlocks = 0; m_landing = false; }

        // Renders the next 32 output words into `out`. The track's delay region is accepted for the family's uniform interface and
        // never read or written. Returns false (state and output untouched) when unprepared or when a table is missing.
        bool processWords(const Tables& tables, pim::DelayRegion& region, WordBlock& out)
        {
            using namespace pim;
            if(!m_prepared || !tables.valid()) return false;
            if(m_landing) { m_dsp.hard = m_cpu.hard; m_landing = false; }
            auto& s = m_state;
            const Raw& c = m_dsp;

            // 1. pitch envelope: pitch word P (the mode frequencies scale with it) and the exciter's 48-bit step
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, c.tens, c.tensDecay, 22);

            // 2. the exciter sample at that rate (it may read up to 66 words of the zero pad past its end within a block)
            WordBlock excitation{};
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSample(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 3. drive: gain 2 * HARD, then the hammer low-pass
            WordBlock drive{}, hammer{};
            for(size_t n = 0; n < blockLength; ++n) drive[n] = lim(wrap56(mpy(excitation[n], c.hard) * 2));
            leakyOnePole(s.hammer, s.hammerCoefficient, drive, hammer);

            // 4. the three free decays (independent, feed nothing)
            s.dead[2] = lim(mpy(0x7f5c29, s.dead[2]));
            s.dead[0] = lim(mpy(0x7ef9db, s.dead[0]));
            s.dead[1] = lim(mpy(0x47ae14, s.dead[1]));

            // 5. click bus: the first drive sample plus the state, then a one-pole ring (pole 0.3) of the state seeded only by
            //    y18 / y19, which are zero in every state the firmware reaches
            WordBlock bus{};
            {
                int64_t acc = up24(s.clickState);
                int32_t previous = s.clickInput;
                bus[0] = lim(wrap56(up24(drive[0]) + acc));
                for(size_t k = 0; k < blockLength; ++k)
                {
                    const int32_t held = lim(acc);
                    if(k + 1 < blockLength) bus[k + 1] = held;
                    acc = wrap56(acc - up24(previous));
                    previous = 0;
                    acc = wrap56(acc - mpy(held, 0x59999a));
                }
                s.clickState = lim(acc);
                s.clickInput = 0;
            }

            // 6. eight modal resonators driven by the hammer, added into the bus; one radius for all of them
            const int32_t index = lim(mpy(0x1ff, c.radius));
            const int32_t radius = tables.radius[clampIndex(lim(mpy(index, s.radiusScale)))];
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], pitch.word));
                const int32_t gain = lim(mpy(modeGain[j], c.gain));
                modalRun(modalCoefficients(radius, taylorCosine(w), gain), s.modes[j], hammer, bus);
            }

            // 7. output: the bus times the amplitude envelope of the previous block, half scale
            const int32_t envelope = s.amplitude;
            s.amplitude = lim(mpy(c.dec, envelope));
            const int32_t half = envelope >> 1;
            for(size_t n = 0; n < blockLength; ++n) out[n] = lim(mpy(half, bus[n]));
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            region.writeY20(scratch20);
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (envelopes, exciter pointer, coefficient words) stays integer per
        // block, the audio runs in float (fnaMdVoiceFloat.h); Exact renders processWords, the oracle.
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
            if(!m_prepared || !tables.valid()) return false;
            if(m_landing) { m_dsp.hard = m_cpu.hard; m_landing = false; }
            auto& s = m_state;
            auto& f = m_float;
            const Raw& c = m_dsp;

            // 1. pitch envelope and the exciter (exact pointer, float interpolation)
            const PitchOut pitch = pitchEnvelope(s.pitchEnvelope, c.ptch, c.tens, c.tensDecay, 22);
            alignas(16) float excitation[blockLength];
            const SampleView sample{tables.exciter, exciterBase, exciterLength};
            int32_t scratch20 = 0;
            playSampleFloat(sample, s.exciterPointer, s.exciterFraction, pitch.step, excitation, &scratch20);

            // 2. drive: gain 2 HARD, then the hammer low-pass
            alignas(16) float drive[blockLength], hammer[blockLength];
            const float hard2 = 2.0f * word(c.hard);
            for(size_t n = 0; n < blockLength; ++n) drive[n] = sat(excitation[n] * hard2);
            mdvoice::leaky(f.hammer, word(s.hammerCoefficient), drive, hammer);

            // 3. the three free decays (independent, feed nothing)
            s.dead[2] = lim(mpy(0x7f5c29, s.dead[2]));
            s.dead[0] = lim(mpy(0x7ef9db, s.dead[0]));
            s.dead[1] = lim(mpy(0x47ae14, s.dead[1]));

            // 4. click bus: the first drive sample only. Its ring state (y18, y19) is zero in every state the firmware reaches, so the ring stays zero.
            alignas(16) float bus[blockLength] = {};
            bus[0] = drive[0];

            // 5. eight modal resonators driven by the hammer, added into the bus; one radius for all of them
            const int32_t index = lim(mpy(0x1ff, c.radius));
            const int32_t radius = tables.radius[clampIndex(lim(mpy(index, s.radiusScale)))];
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], pitch.word));
                const int32_t gain = lim(mpy(modeGain[j], c.gain));
                const auto m = modalCoefficients(radius, taylorCosine(w), gain);
                f.modes.a[j] = 1.0 + mdvoice::wordD(m.c1);
                f.modes.c0[j] = mdvoice::wordD(m.c0);
                f.modes.c2[j] = mdvoice::wordD(m.c2);
            }
            f.modes.run(hammer, bus);

            // 6. output: the bus times the amplitude envelope of the previous block, half scale
            const int32_t envelope = s.amplitude;
            s.amplitude = lim(mpy(c.dec, envelope));
            const float half = word(envelope >> 1) * kOutputLevel;
            for(size_t n = 0; n < blockLength; ++n) out[n] = half * sat(bus[n]);
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            region.writeY20(scratch20);
            return true;
        }

    private:
        static int clampIndex(const int32_t index) { return index < 0 ? 0 : index > 511 ? 511 : int(index); }

        // Closed forms (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): frequency word round(2^23 sqrt2 2 pi n_j / 44100) for n = 306 432 512 551 743 826 1464 1538,
        // and the gains round(2^23 g) for g = -0.2 -0.2 -0.4 -0.4 -0.6 x4. (All eight radius-index scales are 511.)
        static constexpr std::array<int32_t, modeCount> modeFrequency{517211, 730180, 865398, 931318, 1255842, 1396131, 2474499, 2599576};
        static constexpr std::array<int32_t, modeCount> modeGain{-1677722, -1677722, -3355443, -3355443, -5033165, -5033165, -5033165, -5033165};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.radius;
            case 5: return &m_dsp.tens;
            case 6: return &m_dsp.tensDecay;
            case 7: return &m_dsp.gain;
            case 8: return &m_state.hammerCoefficient;
            case 9: return &m_state.radiusScale;
            case 0xa: return &m_state.amplitude;
            case 0xb: return &m_state.exciterFraction;
            case 0xc: return &m_state.exciterPointer;
            case 0xd: return &m_state.hammer;
            case 0xe: return &m_state.pitchEnvelope;
            case 0xf: case 0x10: case 0x11: return &m_state.linePointer[index - 0xf];
            case 0x12: case 0x13: case 0x14: return &m_state.constants[index - 0x12];
            case 0x15: case 0x16: case 0x17: return &m_state.cleared[index - 0x15];
            case 0x18: return &m_state.clickState;
            case 0x19: return &m_state.clickInput;
            case 0x1a: return &m_state.reserved0;
            case 0x1b: return &m_state.reserved1;
            case 0x1c: case 0x1d: case 0x1e: return &m_state.dead[index - 0x1c];
            default:
                if(index >= 0x21 && index <= 0x38)
                {
                    const auto& mode = m_state.modes[(index - 0x21) / 3];
                    switch((index - 0x21) % 3)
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
            float hammer = 0;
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

    // FNA's default P-I-ML controls: the default knobs through the laws.
    inline PiMlCandidate::Raw defaultPiMlControls(const PiMlCandidate::Tables& tables)
    {
        PiMlCandidate::Raw raw;
        PiMlCandidate::fromKnobs(PiMlCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
