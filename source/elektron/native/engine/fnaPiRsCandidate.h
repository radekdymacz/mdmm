#pragma once

#include "fnaMdVoiceFloat.h"
#include "fnaPiArith.h"
#include "fnaPiTables.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace fna
{
    // Independent P-I-RS (physical-instrument rim shot, original id 69) source, written from the arithmetic specified in
    // docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): integer words of 24 bits, 56-bit accumulators in int64, a limiter on every accumulator-to-word move.
    // Per 32-sample block, forever (also while silent), it renders
    //   a 586-word click sample played at the pitch rate (48-bit pointer, linear interpolation, the first sample read at the
    //     current pointer) times the drive gain (HARD), through a one-pole exciter low-pass (a one-sample delay),
    //   a rattle: Fibonacci noise mod 2^24, one-pole low-passed, gated once per block by comparing the last Fibonacci value
    //     with the decaying gate level (RDEC) and scaled by RVOL, added to the direct path,
    //   a three-line feedback delay network (fixed delays 245 / 257 / 331 samples, one-pole loss filters whose coefficient
    //     rises 0.2 -> 0.5 after a trigger, a scattering junction of gain 0.99 whose coupling follows DEC) whose lines are the
    //     TRACK's delay memory (pim::DelayRegion, shared with every other P-I machine on the track), and a one-pole
    //     high-pass of the summed line outputs (two samples late),
    //   eight two-pole modal resonators (frequencies fixed multiples of the pitch word, T60 from DEC, the upper four scaled
    //     by RING) driven by that high-passed network, added to the direct path.
    // The output is the limited sum of the direct path (click + rattle) and the modes.
    //
    // Original quirks carried exactly (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): the two pitch envelopes that decay but never reach the audio (their
    // record words are kept exact; PTCH is the only pitch control); the init that overwrites y5 and RVOL until the CPU sends
    // them again (initHoldBlocks); the stale register that feeds the rattle amplitude when the gate does not fire (x0 keeps the
    // last low-passed noise sample); the Fibonacci generator that restarts every block from (t31, t33), so t32 is skipped
    // (state words y22 = t32, y23 = t31); the noise low-pass state y27 that init never clears; the dead gate flag y25; the
    // high-pass output two samples late; the loss ramp 0.5 - 0.3 y26; the sample pointer that is clamped only after a block, so
    // a block reads up to 66 words of the zero pad past the click's end. The two discarded junk reads of the interpolation loop
    // and CPU uploads that land in the middle of a block (an emulator timing artefact) are not modelled.
    //
    // No allocation, no locks, no tables of its own (Tables borrows them).
    class PiRsCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 6;                 // PTCH DEC HARD RING RVOL RDEC
        static constexpr int initHoldBlocks = 12;                    // the CPU's y5 and RVOL land about 12 blocks after an init
        static constexpr size_t modeCount = 8;
        static constexpr uint32_t clickBase = 0x144cb2, clickLength = 586, clickEnd = 0x144efc;
        static constexpr unsigned recordWordCount = 0x79;            // highest record index: Y 1..0x39, X (index 0x40 + offset) 0x2a..0x39
        static constexpr unsigned xSpace = 0x40;                     // record index offset of the X-space words
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed: click 586 words (X:$144cb2, the zero pad is implicit), radius R[512], decay C[512] (the family tables) and
        // rattleDecay T3[64] (the CPU's rattle-gate decay by RDEC).
        struct Tables
        {
            const int32_t* click = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decay = nullptr;
            const int32_t* rattleDecay = nullptr;
            [[nodiscard]] bool valid() const { return click && radius && decay && rattleDecay; }
            static Tables fromView(const PiFnaTables::View& v) { return {v.clickRs, v.radius, v.decay, v.rsRattleDecay}; }
        };

        // The eight words the CPU writes into the voice record (y1..y8), signed 24-bit. y4 and y5 are written 0 and never
        // influence the sound.
        struct Raw
        {
            int32_t ptch = 0;   // y1 pitch word (sample rate and mode frequencies)
            int32_t dec = 0;    // y2 decay index scale (radius table and coupling table)
            int32_t hard = 0;   // y3 exciter drive gain
            int32_t y4 = 0;     // written 0, never read
            int32_t y5 = 0;     // written 0, read only by dead code (an init overwrites it)
            int32_t rvol = 0;   // y6 rattle level (an init overwrites it)
            int32_t rdec = 0;   // y7 rattle-gate decay per block
            int32_t ring = 0;   // y8 gain scale of modes 4..7
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && y4 == o.y4 && y5 == o.y5 && rvol == o.rvol &&
                       rdec == o.rdec && ring == o.ring;
            }
        };

        // One resonator: the 48-bit accumulator in two words (high: X, low: Y, raw) and the limited previous output (X).
        struct Mode { int32_t high = 0, low = 0, previous = 0; };

        // The DSP state words, signed 24-bit (pointers are absolute word addresses).
        struct State
        {
            int32_t deadA = 0;                                 // yf  decaying register, never reaches the audio
            int32_t fraction = 0;                              // y10 sample pointer fraction
            int32_t pointer = int32_t(clickBase);              // y11 sample pointer integer address
            int32_t exciter = 0;                               // y12 exciter low-pass state
            int32_t deadB = 0;                                 // y13 decaying register, never reaches the audio
            std::array<int32_t, 3> writePointer{int32_t(pim::delayRegionAddress(0)), int32_t(pim::delayRegionAddress(0) + 0x200),
                                                int32_t(pim::delayRegionAddress(0) + 0x400)};   // y14..y16
            std::array<int32_t, 3> readOffset{0x10b, 0xff, 0xb5};   // y17..y19 (512 - offset = the delays 245, 257, 331)
            int32_t highpassPole = 0xccccd;                    // y1c output high-pass pole 0.1 (init)
            std::array<int32_t, 3> loss{};                     // y1d..y1f loss low-pass states
            int32_t highpass = 0, highpassInput = 0;           // y20, y21
            int32_t noiseFirst = 0xa, noiseSecond = 1;         // y22 (= t32), y23 (= t31) Fibonacci generator
            int32_t gate = 0;                                  // y24 rattle gate level
            int32_t gateFlag = 0;                              // y25 written, never read
            int32_t lossRamp = 0;                              // y26
            int32_t noiseLowpass = 0;                          // y27 never initialised by init
            std::array<Mode, modeCount> modes{};
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        // DEC indexes the tables (written as `word << 9`, never negative) and a negative PTCH would run the click pointer backwards
        // into the memory below it, which the original fills with other data: both are refused.
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && r.ptch >= 0 && validWord(r.dec) && r.dec >= 0 && validWord(r.hard) && validWord(r.y4) &&
                   validWord(r.y5) && validWord(r.rvol) && validWord(r.rdec) && validWord(r.ring);
        }

        // ---- control laws (CPU writer $203f34; six effective 14-bit words, nominal word = 128 * knob) ----
        // PTCH w0, DEC w1, HARD w2, RING w3, RVOL w4, RDEC w5 (the other two words of the writer are ignored); y4 = y5 = 0.
        static bool setWord(Raw& raw, const size_t index, const uint32_t w, const Tables& tables)
        {
            if(index >= parameterCount || w > 16383 || !tables.valid()) return false;
            raw.y4 = raw.y5 = 0;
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
            case 3: raw.ring = int32_t((w * w) >> 5); break;
            case 4: raw.rvol = int32_t((w * w) >> 5); break;
            default: raw.rdec = tables.rattleDecay[w >> 8]; break;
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
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 64, 64, 64, 64}; }
        // A pooled voice's semitone ratio scales the pitch word (the sample rate and the modal frequencies follow it).
        static Raw pitched(Raw raw, const double ratio)
        {
            if(ratio == 1.0) return raw;
            const double scaled = std::floor(double(raw.ptch) * ratio + 0.5);
            raw.ptch = int32_t(scaled < 0.0 ? 0.0 : scaled > 8388607.0 ? 8388607.0 : scaled);
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_float = {};
            m_spare = {};
            m_dsp = m_cpu = {};
            m_heldBlocks = 0;
            m_landing = false;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // The CPU's control upload. y5 and RVOL are what an init overwrites: while the upload that follows an init is still to
        // come (initMachine) they wait for it; every other time all words reach the DSP at once.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = raw;
            const int32_t heldY5 = m_dsp.y5, heldRvol = m_dsp.rvol;
            m_dsp = raw;
            if(m_heldBlocks > 0 || m_landing) { m_dsp.y5 = heldY5; m_dsp.rvol = heldRvol; }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`: clears the exciter state, the eight resonators, the loss filters and the
        // high-pass, seeds the noise generator (10, 1), points the three lines at the track's delay region, writes the
        // high-pass pole and y5 / RVOL = $7ffcb9. The click pointer, the two dead registers, the rattle gate, the loss ramp, the
        // noise low-pass state, the other control words and the delay memory are left alone. Exactly the original routine (no
        // CPU upload follows by itself).
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            auto& s = m_state;
            s.exciter = 0;
            s.modes = {};
            for(unsigned i = 0x2a; i <= 0x39; ++i) m_spare[i] = 0;   // the modes' Y partner words are cleared with them
            s.loss = {};
            s.highpass = s.highpassInput = 0;
            m_float.exciter = m_float.highpass = m_float.highpassInput = 0.0f;
            m_float.loss = {};
            m_float.modes.clear();
            m_dsp.y5 = m_dsp.rvol = 0x7ffcb9;
            const uint32_t base = pim::delayRegionAddress(track);
            s.writePointer = {int32_t(base), int32_t(base + 0x200), int32_t(base + 0x400)};
            s.readOffset = {0x10b, 0xff, 0xb5};
            s.highpassPole = 0xccccd;
            s.noiseFirst = 0xa;
            s.noiseSecond = 1;
            return true;
        }
        // init() plus the CPU upload that follows it about 12 blocks later: y5 and RVOL stay at the init values for
        // initHoldBlocks blocks, then take the CPU's words.
        bool initMachine(const size_t track)
        {
            if(!init(track)) return false;
            m_heldBlocks = initHoldBlocks;
            m_landing = false;
            return true;
        }
        // Trigger: restarts the click pointer, re-arms the two dead registers, the rattle gate and the loss ramp and clears the
        // dead gate flag. The exciter state, the lines, the high-pass, the noise generator and the resonators keep ringing (a
        // retrigger is additive).
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.fraction = 0;
            s.pointer = int32_t(clickBase);
            s.deadA = s.deadB = 0x7fffff;
            s.gate = s.lossRamp = 0x7fffff;
            s.gateFlag = 0;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        [[nodiscard]] int heldBlocks() const { return m_heldBlocks; }

        // The record by its original index (Y words 1..0x3f; X words as 0x40 + offset); 0 outside the record. Test seam.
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
            if(m_landing) { m_dsp.y5 = m_cpu.y5; m_dsp.rvol = m_cpu.rvol; m_landing = false; }
            auto& s = m_state;
            const Raw& c = m_dsp;

            // 1. the two dead registers decay; the pitch word is PTCH itself and the 48-bit pointer step is 4 PTCH
            s.deadA = lim(mpy(s.deadA, 0x7f7cee));
            s.deadB = lim(mpy(s.deadB, 0x7c28f6));
            const int64_t step = int64_t(c.ptch) * 4;

            // 2. the click at that rate: 32 pointer values from the current pointer (each a 48-bit value limited when stored),
            //    the block-end pointer clamped to the click's end; linear interpolation 2 (S0 (2^24 - f) + S1 f)
            std::array<int32_t, blockLength> address{};
            std::array<uint32_t, blockLength> fraction{};
            const int64_t start = wrap56(up24(s.pointer) + int64_t(uint32_t(s.fraction) & 0xffffff));
            for(size_t k = 0; k < blockLength; ++k) limit48(wrap56(start + int64_t(k) * step), address[k], fraction[k]);
            int64_t end = wrap56(start + int64_t(blockLength) * step);
            if(end >= up24(int32_t(clickEnd))) end = up24(int32_t(clickEnd));
            s.pointer = highWord(end);
            s.fraction = wrap24(int64_t(lowWord(end)));
            WordBlock drive{};
            for(size_t k = 0; k < blockLength; ++k)
            {
                const uint32_t at = uint32_t(address[k]) & 0xffffff;
                const int32_t first = clickAt(tables, at), second = clickAt(tables, at + 1);
                const int32_t excitation = lim(wrap56(-mpySignedUnsigned(first, fraction[k]) + up24(first) + up24(first) + mpySignedUnsigned(second, fraction[k])));
                drive[k] = lim(wrap56(mpy(c.hard, excitation) * 16));
            }

            // 3. the rattle gate, the loss ramp and the dead flag decay (each from its old value); coupling c from DEC (the
            //    decay per 128 samples), k = c / sqrt 2, the loss coefficient g = 0.5 - 0.3 ramp
            s.lossRamp = lim(mpy(0x7f5c29, s.lossRamp));
            {
                const int32_t gate = lim(mpy(c.rdec, s.gate));
                s.gateFlag = lim(mpy(0x47ae14, s.gateFlag));
                s.gate = gate;
            }
            const int32_t coupling = tables.decay[clampIndex(lim(mpy(100, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));
            const int32_t gain = lim(wrap56(up24(0x400000) + mpy(s.lossRamp, -0x266666)));

            // 4. exciter low-pass (fixed pole), then the three line reads (delays fixed) through the loss low-pass (g)
            WordBlock exciter{};
            leakyOnePole(s.exciter, 0x7ffcb9, drive, exciter);
            std::array<WordBlock, lineCount> loss{};
            for(size_t line = 0; line < lineCount; ++line)
            {
                uint32_t read = moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]);
                WordBlock delayed{};
                for(size_t n = 0; n < blockLength; ++n) { delayed[n] = region.at(read); read = moduloAdd(read, 1); }
                leakyOnePole(s.loss[line], gain, delayed, loss[line]);
            }

            // 5. Fibonacci noise mod 2^24 restarting from (t31, t33) every block, then its one-pole low-pass (pole 0.7, y27)
            WordBlock noise{};
            int32_t last = 0;
            {
                uint32_t later = uint32_t(s.noiseSecond) & 0xffffff, earlier = uint32_t(s.noiseFirst) & 0xffffff;
                WordBlock raw{};
                for(size_t m = 0; m < blockLength / 2; ++m)
                {
                    raw[2 * m] = wrap24(int64_t(later));
                    earlier = (earlier + later) & 0xffffff;
                    raw[2 * m + 1] = wrap24(int64_t(earlier));
                    later = (later + earlier) & 0xffffff;
                }
                s.noiseFirst = wrap24(int64_t(later));      // t32
                s.noiseSecond = wrap24(int64_t(earlier));   // t31
                last = s.noiseSecond;
                int64_t acc = up24(s.noiseLowpass);
                for(size_t n = 0; n < blockLength; ++n)
                {
                    noise[n] = lim(acc);
                    acc = wrap56(acc + up24(raw[n]) + mpy(-0x266666, noise[n]));
                }
                s.noiseLowpass = lim(acc);
            }

            // 6. the gate: fires when |last Fibonacci value| >= gate level, which also sets the (dead) flag. When it does not
            //    fire the amplitude is multiplied by the STALE register: the last low-passed noise sample of the block.
            int32_t gateTerm = noise[blockLength - 1];
            if(std::abs(int64_t(last)) >= int64_t(s.gate)) { gateTerm = 0x7fffff; s.gateFlag = 0x7fffff; }
            const int32_t amplitude = lim(mpy(0x266666, lim(mpy(c.rvol, lim(mpy(s.gate, gateTerm))))));
            WordBlock direct{}, feed{};
            for(size_t n = 0; n < blockLength; ++n)
            {
                direct[n] = lim(wrap56(up24(drive[n]) + mpy(amplitude, noise[n])));
                feed[n] = lim(wrap56(up24(exciter[n]) + mpy(amplitude, noise[n])));
            }

            // 7. scattering junction (gain 0.99), written back at the write pointers (which advance 32 words); the value
            //    streams are written line 3, line 2, line 1
            {
                constexpr int32_t junction = 0x7eb852;
                WordBlock line1{}, line2{}, line3{};
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int64_t injection = mpy(feed[n], junction);
                    line3[n] = lim(wrap56(injection + mpy(coupling, loss[0][n])));
                    line2[n] = lim(wrap56(injection + mpy(half, loss[1][n]) + mpy(half, loss[2][n])));
                    line1[n] = lim(wrap56(injection - mpy(half, loss[1][n]) + mpy(half, loss[2][n])));
                }
                uint32_t write1 = uint32_t(s.writePointer[0]) & 0xffffff, write2 = uint32_t(s.writePointer[1]) & 0xffffff,
                         write3 = uint32_t(s.writePointer[2]) & 0xffffff;
                for(size_t n = 0; n < blockLength; ++n) { region.at(write3) = line3[n]; write3 = moduloAdd(write3, 1); }
                for(size_t n = 0; n < blockLength; ++n) { region.at(write2) = line2[n]; write2 = moduloAdd(write2, 1); }
                for(size_t n = 0; n < blockLength; ++n) { region.at(write1) = line1[n]; write1 = moduloAdd(write1, 1); }
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
                region.writeY20(line1[0]);
            }

            // 8. one-pole high-pass of the summed line outputs, two samples late (HP[0] = HP[1] = the old state)
            WordBlock highpassed{};
            {
                int32_t older = s.highpass, previousInput = s.highpassInput;
                int64_t acc = up24(s.highpass);
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int64_t sum = wrap56(up24(loss[1][n]) + up24(loss[2][n]) + up24(loss[0][n]));
                    highpassed[n] = older;
                    older = lim(acc);
                    acc = wrap56(acc - up24(previousInput));
                    acc = wrap56(acc + sum);
                    previousInput = lim(sum);
                    acc = wrap56(acc - mpy(older, s.highpassPole));
                }
                s.highpassInput = previousInput;
                s.highpass = lim(acc);
            }

            // 9. eight modal resonators driven by the high-passed network, added into the direct path. The upper four gains are
            //    scaled by RING.
            WordBlock bus = direct;
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], c.ptch));
                const int32_t radius = tables.radius[clampIndex(lim(mpy(modeRadiusScale[j], c.dec)))];
                const int32_t gainJ = j < 4 ? modeGain[j] : lim(mpy(c.ring, modeGain[j]));
                runMode(modalCoefficients(radius, taylorCosine(w), gainJ), s.modes[j], highpassed, bus);
            }
            out = bus;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the control path (dead registers, click pointer, gate, coefficient words, the
        // Fibonacci generator) stays integer per block, the audio runs in float (fnaMdVoiceFloat.h); Exact renders processWords, the oracle.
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
            if(m_landing) { m_dsp.y5 = m_cpu.y5; m_dsp.rvol = m_cpu.rvol; m_landing = false; }
            auto& s = m_state;
            auto& f = m_float;
            const Raw& c = m_dsp;

            // 1. the dead registers (integer), the click at the pitch rate: exact pointer, float interpolation, drive 16 HARD
            s.deadA = lim(mpy(s.deadA, 0x7f7cee));
            s.deadB = lim(mpy(s.deadB, 0x7c28f6));
            alignas(16) float drive[blockLength];
            {
                alignas(16) float excitation[blockLength];
                const SampleView sample{tables.click, clickBase, clickLength};
                playSampleFloat(sample, s.pointer, s.fraction, int64_t(c.ptch) * 4, excitation, nullptr, true);
                const float drive16 = 16.0f * word(c.hard);
                for(size_t k = 0; k < blockLength; ++k) drive[k] = sat(drive16 * excitation[k]);
            }

            // 2. gate, ramp, coupling (integer control)
            s.lossRamp = lim(mpy(0x7f5c29, s.lossRamp));
            {
                const int32_t gate = lim(mpy(c.rdec, s.gate));
                s.gateFlag = lim(mpy(0x47ae14, s.gateFlag));
                s.gate = gate;
            }
            const int32_t coupling = tables.decay[clampIndex(lim(mpy(100, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));
            const int32_t gain = lim(wrap56(up24(0x400000) + mpy(s.lossRamp, -0x266666)));

            // 3. exciter low-pass, the three line reads through the loss low-pass
            alignas(16) float exciter[blockLength];
            alignas(16) float loss[lineCount][blockLength];
            mdvoice::leaky(f.exciter, word(0x7ffcb9), drive, exciter);
            for(size_t line = 0; line < lineCount; ++line)
            {
                alignas(16) float delayed[blockLength];
                readLine(region, moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]), delayed);
                mdvoice::leaky(f.loss[line], word(gain), delayed, loss[line]);
            }

            // 4. Fibonacci noise (exact integers), its one-pole low-pass (pole 0.7) in float
            alignas(16) float noise[blockLength];
            int32_t last = 0;
            {
                uint32_t later = uint32_t(s.noiseSecond) & 0xffffff, earlier = uint32_t(s.noiseFirst) & 0xffffff;
                alignas(16) float raw[blockLength];
                for(size_t m = 0; m < blockLength / 2; ++m)
                {
                    raw[2 * m] = word(wrap24(int64_t(later)));
                    earlier = (earlier + later) & 0xffffff;
                    raw[2 * m + 1] = word(wrap24(int64_t(earlier)));
                    later = (later + earlier) & 0xffffff;
                }
                s.noiseFirst = wrap24(int64_t(later));
                s.noiseSecond = wrap24(int64_t(earlier));
                last = s.noiseSecond;
                constexpr float pole = float(-0x266666) / 8388608.0f;
                float acc = f.noiseLowpass;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float filtered = sat(acc);
                    acc = acc + raw[n] + pole * filtered;
                    noise[n] = filtered;
                }
                f.noiseLowpass = sat(acc);
            }

            // 5. the gate (the stale register, the block's last low-passed noise sample, when it does not fire)
            float gateTerm = noise[blockLength - 1];
            if(std::abs(int64_t(last)) >= int64_t(s.gate)) { gateTerm = mdvoice::maximum; s.gateFlag = 0x7fffff; }
            const float amplitude = word(0x266666) * (word(c.rvol) * (word(s.gate) * gateTerm));
            alignas(16) float bus[blockLength], feed[blockLength];
            for(size_t n = 0; n < blockLength; ++n)
            {
                bus[n] = sat(drive[n] + amplitude * noise[n]);
                feed[n] = sat(exciter[n] + amplitude * noise[n]);
            }

            // 6. scattering junction (0.99), written back as words
            {
                const float junction = word(0x7eb852), h = word(half), cp = word(coupling);
                int32_t line1[blockLength], line2[blockLength], line3[blockLength];
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float injection = feed[n] * junction;
                    line3[n] = mdvoice::toWord(sat(injection + cp * loss[0][n]));
                    line2[n] = mdvoice::toWord(sat(injection + h * (loss[1][n] + loss[2][n])));
                    line1[n] = mdvoice::toWord(sat(injection + h * (loss[2][n] - loss[1][n])));
                }
                const uint32_t write1 = writeLine(region, uint32_t(s.writePointer[0]) & 0xffffff, line1);
                const uint32_t write2 = writeLine(region, uint32_t(s.writePointer[1]) & 0xffffff, line2);
                const uint32_t write3 = writeLine(region, uint32_t(s.writePointer[2]) & 0xffffff, line3);
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
                region.writeY20(line1[0]);
            }

            // 7. one-pole high-pass of the summed line outputs, two samples late
            alignas(16) float highpassed[blockLength];
            {
                const float pole = word(s.highpassPole);
                float older = f.highpass, previousInput = f.highpassInput, acc = f.highpass;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float sum = loss[1][n] + loss[2][n] + loss[0][n];
                    highpassed[n] = older;
                    older = sat(acc);
                    acc = acc - previousInput + sum - older * pole;
                    previousInput = sat(sum);
                }
                mdvoice::flush(acc);
                f.highpassInput = previousInput;
                f.highpass = sat(acc);
            }

            // 8. eight modal resonators driven by the high-passed network, added into the direct path
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], c.ptch));
                const int32_t radius = tables.radius[clampIndex(lim(mpy(modeRadiusScale[j], c.dec)))];
                const int32_t gainJ = j < 4 ? modeGain[j] : lim(mpy(c.ring, modeGain[j]));
                const auto m = modalCoefficients(radius, taylorCosine(w), gainJ);
                f.modes.a[j] = 1.0 + mdvoice::wordD(m.c1);
                f.modes.c0[j] = mdvoice::wordD(m.c0);
                f.modes.c2[j] = mdvoice::wordD(m.c2);
            }
            f.modes.run(highpassed, bus);
            for(size_t n = 0; n < blockLength; ++n) out[n] = sat(bus[n]) * kOutputLevel;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

    private:
        static int clampIndex(const int32_t index) { return index < 0 ? 0 : index > 511 ? 511 : int(index); }
        // The click word at an absolute address; the 240-word zero pad that follows it (and anything else) reads zero.
        static int32_t clickAt(const Tables& tables, const uint32_t address)
        {
            const uint32_t offset = (address & 0xffffff) - clickBase;
            return offset < clickLength ? tables.click[offset] : 0;
        }
        // One resonator over a block, driven by `in`, added into `bus` (each store limited); the state is a 48-bit long store.
        static void runMode(const pim::ModalCoefficients& c, Mode& mode, const WordBlock& in, WordBlock& bus)
        {
            using namespace pim;
            int64_t acc = wrap56(up24(mode.high) + int64_t(uint32_t(mode.low) & 0xffffff));
            int32_t previous = mode.previous;
            for(size_t n = 0; n < blockLength; ++n)
            {
                const int32_t output = lim(acc);
                acc = wrap56(acc + mpy(previous, c.c0));
                acc = wrap56(acc + mpy(output, c.c1));
                acc = wrap56(acc + mpy(c.c2, in[n]));
                previous = output;
                bus[n] = lim(wrap56(up24(bus[n]) + acc));
            }
            int32_t high = 0; uint32_t low = 0;
            limit48(acc, high, low);
            mode.high = high;
            mode.low = wrap24(int64_t(low));
            mode.previous = previous;
        }

        // Closed forms (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): frequency words round(2^23 sqrt2 2 pi f_j / 44100) for f = 105.0 169.7 204.8 300.2 479.7
        // 487.9 732.6 769.3 Hz at PTCH 64 (the same words as P-I-SD), the radius-index scales and the gains round(2^23 h_j) for
        // h = -.1625 -.104 -.052 -.026 -.018 -.009 -.0018 -.00045.
        static constexpr std::array<int32_t, modeCount> modeFrequency{177474, 286832, 346159, 507407, 810804, 824664, 1238264, 1300295};
        static constexpr std::array<int32_t, modeCount> modeRadiusScale{13, 34, 37, 26, 21, 256, 256, 511};
        static constexpr std::array<int32_t, modeCount> modeGain{-1363149, -872415, -436208, -218104, -150995, -75497, -15099, -3775};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            if(index == 0 || index > recordWordCount) return nullptr;
            if(index >= xSpace)
            {
                const unsigned offset = index - xSpace;
                if(offset >= 0x2a && offset <= 0x39) return &modeWord(m_state.modes[(offset - 0x2a) / 2], (offset - 0x2a) % 2 == 0 ? 0 : 2);
                return &m_spare[index];
            }
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.y4;
            case 5: return &m_dsp.y5;
            case 6: return &m_dsp.rvol;
            case 7: return &m_dsp.rdec;
            case 8: return &m_dsp.ring;
            case 0xf: return &m_state.deadA;
            case 0x10: return &m_state.fraction;
            case 0x11: return &m_state.pointer;
            case 0x12: return &m_state.exciter;
            case 0x13: return &m_state.deadB;
            case 0x14: case 0x15: case 0x16: return &m_state.writePointer[index - 0x14];
            case 0x17: case 0x18: case 0x19: return &m_state.readOffset[index - 0x17];
            case 0x1c: return &m_state.highpassPole;
            case 0x1d: case 0x1e: case 0x1f: return &m_state.loss[index - 0x1d];
            case 0x20: return &m_state.highpass;
            case 0x21: return &m_state.highpassInput;
            case 0x22: return &m_state.noiseFirst;
            case 0x23: return &m_state.noiseSecond;
            case 0x24: return &m_state.gate;
            case 0x25: return &m_state.gateFlag;
            case 0x26: return &m_state.lossRamp;
            case 0x27: return &m_state.noiseLowpass;
            default:
                if(index >= 0x2a && index <= 0x39 && (index - 0x2a) % 2 == 0) return &modeWord(m_state.modes[(index - 0x2a) / 2], 1);
                return &m_spare[index];
            }
        }
        static const int32_t& modeWord(const Mode& mode, const int which) { return which == 0 ? mode.high : which == 1 ? mode.low : mode.previous; }
        static int32_t& modeWord(Mode& mode, const int which) { return which == 0 ? mode.high : which == 1 ? mode.low : mode.previous; }

        // The float path's audio state (the control state stays in m_state).
        struct FloatState
        {
            float exciter = 0, highpass = 0, highpassInput = 0, noiseLowpass = 0;
            std::array<float, 3> loss{};
            mdvoice::ModalBank<modeCount> modes{};
        };
        Raw m_dsp{}, m_cpu{};
        State m_state{};
        FloatState m_float{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        std::array<int32_t, recordWordCount + 1> m_spare{};   // record words the machine never reads or writes (kept for the exact round trip)
        int m_heldBlocks = 0;
        bool m_landing = false;
        bool m_prepared = false;
    };

    // FNA's default P-I-RS controls: the default knobs through the laws.
    inline PiRsCandidate::Raw defaultPiRsControls(const PiRsCandidate::Tables& tables)
    {
        PiRsCandidate::Raw raw;
        PiRsCandidate::fromKnobs(PiRsCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
