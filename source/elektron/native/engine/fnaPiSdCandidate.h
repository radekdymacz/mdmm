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
    // Independent P-I-SD (physical-instrument snare drum with rattle, original id 65) source, written from the arithmetic
    // specified in docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine): integer words of 24 bits, 56-bit accumulators in int64, a limiter on every
    // accumulator-to-word move. Per 32-sample block, forever (also while silent), it renders
    //   two pitch envelopes (long 0.996 per block, short 0.97 per block) that set one pitch word P and the sample step,
    //   a 1,131-word drum-hit sample played at that step with linear interpolation, INVERTED in polarity (48-bit pointer),
    //   a one-pole "hammer" low-pass of the hit (the eighth word, HAMR),
    //   a three-line feedback delay network (fixed delays 245 / 257 / 331 samples, one-pole loss filters whose coefficient
    //     rises 0.1 -> 0.4 after a trigger, a scattering junction of gain 0.99 whose coupling follows DEC) whose lines are the
    //     TRACK's delay memory (pim::DelayRegion, shared with every other P-I machine on the track), and a one-pole
    //     high-pass of its output,
    //   a rattle: Fibonacci noise mod 2^24, one-pole low-passed, gated once per block by comparing the last Fibonacci value
    //     with the decaying gate level (RDEC) and scaled by RVOL,
    //   eight two-pole modal resonators (frequencies fixed multiples of the pitch word, T60 from DEC, the upper four scaled
    //     by RING) driven by the hammer output plus rattle.
    // The output is lim(2 hit + 1.4 A noise + highpass(network)[n-1]) + sum of the modes.
    //
    // Original quirks carried exactly (README / docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): the junk bit in the interpolation weights (bit 0 of the integer
    // part of the block-end pointer, and of the pointer one step further, is shifted into bit 23 of the first two fraction
    // words); the stale register that feeds the rattle amplitude when the gate does not fire; the noise low-pass state y27
    // that init never clears; the dead gate flag y25 and the unread y1b; the init that overwrites TENS and RVOL until the
    // CPU sends them again (initHoldBlocks); the 79-word read past the sample's end; P saturating while the sample step does
    // not; the two discarded junk reads (no effect, not modelled).
    //
    // No allocation, no locks, no tables of its own (Tables borrows them).
    class PiSdCandidate
    {
    public:
        static constexpr size_t blockLength = pim::blockLength;
        static constexpr size_t parameterCount = 8;                 // PTCH DEC HARD RING TENS RVOL RDEC HAMR
        static constexpr int initHoldBlocks = 12;                    // the CPU's TENS and RVOL land 12 blocks after an init
        static constexpr size_t modeCount = 8;
        static constexpr uint32_t windowBase = 0x142f4b, windowLength = 1131, windowEnd = 0x1433b6;
        static constexpr unsigned recordWordCount = 0x78;            // highest record index: Y 1..0x3f, X (index 0x40 + offset) 0..0x38
        static constexpr unsigned xSpace = 0x40;                     // record index offset of the X-space words
        using Block = std::array<float, blockLength>;
        using WordBlock = pim::WordBlock;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed: window 1,131 words (X:$142f4b, the zero pad is implicit), radius R[512], decay C[512], control T4[256]
        // (the CPU's one-pole table, which HAMR reads), rattleDecay T7[128] (RDEC).
        struct Tables
        {
            const int32_t* window = nullptr;
            const int32_t* radius = nullptr;
            const int32_t* decay = nullptr;
            const int32_t* control = nullptr;
            const int32_t* rattleDecay = nullptr;
            [[nodiscard]] bool valid() const { return window && radius && decay && control && rattleDecay; }
            static Tables fromView(const PiFnaTables::View& v) { return {v.sdWindow, v.radius, v.decay, v.control, v.sdRattleDecay}; }
        };

        // The eight control words the CPU writes into the voice record (y1..y8), signed 24-bit.
        struct Raw
        {
            int32_t ptch = 0;   // y1 pitch word base
            int32_t dec = 0;    // y2 decay index scale (radius table and coupling table)
            int32_t hard = 0;   // y3 weight of the short pitch envelope
            int32_t hamr = 0;   // y4 hammer low-pass coefficient (the eighth word, no knob name in the original)
            int32_t tens = 0;   // y5 weight of the long pitch envelope
            int32_t rvol = 0;   // y6 rattle level
            int32_t rdec = 0;   // y7 rattle-gate decay per block
            int32_t ring = 0;   // y8 gain scale of modes 4..7
            bool operator==(const Raw& o) const
            {
                return ptch == o.ptch && dec == o.dec && hard == o.hard && hamr == o.hamr && tens == o.tens && rvol == o.rvol &&
                       rdec == o.rdec && ring == o.ring;
            }
        };

        // One resonator: the 48-bit accumulator in two words (high: X, low: Y, raw) and the limited previous output (X).
        struct Mode { int32_t high = 0, low = 0, previous = 0; };

        // The DSP state words, signed 24-bit (pointers are absolute word addresses).
        struct State
        {
            int32_t longEnvelope = 0;                          // yf  e1
            int32_t fraction = 0;                              // y11 sample pointer fraction
            int32_t pointer = int32_t(windowBase);             // x11 sample pointer integer address
            int32_t hammer = 0;                                // y12 hammer low-pass state
            int32_t shortEnvelope = 0;                         // y13 e2
            std::array<int32_t, 3> writePointer{int32_t(pim::delayRegionAddress(0)), int32_t(pim::delayRegionAddress(0) + 0x200),
                                                int32_t(pim::delayRegionAddress(0) + 0x400)};   // y14..y16
            std::array<int32_t, 3> readOffset{0x10b, 0xff, 0xb5};   // y17..y19 (512 - offset = the delays 245, 257, 331)
            int32_t reserved = 0x19999a;                       // y1b written by init, never read
            int32_t highpassPole = 0x59999a;                   // y1c output high-pass pole 0.7
            std::array<int32_t, 3> loss{};                     // y1d..y1f loss low-pass states
            int32_t highpass = 0, highpassInput = 0;           // y20, y21
            int32_t noiseFirst = 0, noiseSecond = 0;           // y22, y23 Fibonacci generator
            int32_t gate = 0;                                  // y24 rattle gate level
            int32_t gateFlag = 0;                              // y25 written, never read
            int32_t lossRamp = 0;                              // y26
            int32_t noiseLowpass = 0;                          // y27 never initialised by init
            std::array<Mode, modeCount> modes{};
        };

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        // DEC indexes the tables: it is written as `word << 9` and never negative.
        static bool validControls(const Raw& r)
        {
            return validWord(r.ptch) && validWord(r.dec) && r.dec >= 0 && validWord(r.hard) && validWord(r.hamr) && validWord(r.tens) &&
                   validWord(r.rvol) && validWord(r.rdec) && validWord(r.ring);
        }

        // ---- control laws (CPU writer $203c26; eight effective 14-bit words, nominal word = 128 * knob) ----
        // PTCH w0, DEC w1, HARD w2, RING w3, TENS w4, RVOL w5, RDEC w6, HAMR w7.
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
            case 1: raw.dec = int32_t(w << 9); break;
            case 2: raw.hard = int32_t((w << 5) & 0x1fffe0); break;
            case 3: raw.ring = int32_t((w * w) >> 5); break;
            case 4: raw.tens = int32_t((w << 5) & 0x1fffe0); break;
            case 5: raw.rvol = int32_t((w * w) >> 5); break;
            case 6: raw.rdec = tables.rattleDecay[w >> 7]; break;
            default: raw.hamr = tables.control[w >> 6]; break;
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

        // The CPU's control upload. TENS and RVOL are what an init overwrites: while the upload that follows an init is still
        // to come (initMachine) they wait for it; every other time all eight words reach the DSP at once.
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_cpu = raw;
            m_dsp.ptch = raw.ptch; m_dsp.dec = raw.dec; m_dsp.hard = raw.hard; m_dsp.hamr = raw.hamr;
            m_dsp.rdec = raw.rdec; m_dsp.ring = raw.ring;
            if(m_heldBlocks == 0 && !m_landing) { m_dsp.tens = raw.tens; m_dsp.rvol = raw.rvol; }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_cpu; }
        [[nodiscard]] const Raw& dspControls() const { return m_dsp; }

        // The DSP's machine-change init for `track`: clears the hammer, the loss filters, the high-pass and the eight
        // resonators, seeds the noise generator (10, 1), points the three lines at the track's delay region and writes TENS and
        // RVOL = $7ffcb9. The sample pointer, both pitch envelopes, the rattle gate, the loss ramp, the noise low-pass state
        // and the delay memory are left alone. Exactly the original routine (no CPU upload follows by itself).
        bool init(const size_t track)
        {
            if(!m_prepared || track >= 16) return false;
            auto& s = m_state;
            s.hammer = 0;
            s.modes = {};
            for(unsigned i = 0x29; i <= 0x38; ++i) m_spare[i] = 0;   // the modes' unused Y words are cleared with them
            s.loss = {};
            s.highpass = s.highpassInput = 0;
            m_float.hammer = m_float.highpass = m_float.highpassInput = 0.0f;
            m_float.loss = {};
            m_float.modes.clear();
            m_dsp.tens = m_dsp.rvol = 0x7ffcb9;
            const uint32_t base = pim::delayRegionAddress(track);
            s.writePointer = {int32_t(base), int32_t(base + 0x200), int32_t(base + 0x400)};
            s.readOffset = {0x10b, 0xff, 0xb5};
            s.reserved = 0x19999a;
            s.highpassPole = 0x59999a;
            s.noiseFirst = 0xa;
            s.noiseSecond = 1;
            return true;
        }
        // init() plus the CPU upload that follows it 12 blocks later: TENS and RVOL stay at the init values for
        // initHoldBlocks blocks, then take the CPU's words.
        bool initMachine(const size_t track)
        {
            if(!init(track)) return false;
            m_heldBlocks = initHoldBlocks;
            m_landing = false;
            return true;
        }
        // Trigger: restarts the sample pointer, both pitch envelopes and the rattle gate and loss ramp. The hammer, the
        // resonators, the lines, the high-pass and the noise generator keep ringing (a retrigger is additive).
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.fraction = 0;
            s.pointer = int32_t(windowBase);
            s.longEnvelope = s.shortEnvelope = 0x7fffff;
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
            if(m_landing) { m_dsp.tens = m_cpu.tens; m_dsp.rvol = m_cpu.rvol; m_landing = false; }
            auto& s = m_state;
            const Raw& c = m_dsp;

            // 1. pitch: both envelopes decay, the pitch word is pitch * (0.5 + TENS e1 + HARD e2) * 2 (with the NEW envelope
            //    values) and the 48-bit sample step is that product shifted right by 22
            s.longEnvelope = lim(mpy(0x7f7cee, s.longEnvelope));
            s.shortEnvelope = lim(mpy(0x7c28f6, s.shortEnvelope));
            const int32_t scale = lim(wrap56(mpy(c.tens, s.longEnvelope) + mpy(c.hard, s.shortEnvelope) + up24(0x400000)));
            const int64_t product = wrap56(mpy(scale, c.ptch) * 2);
            const int32_t pitchWord = lim(product);
            const int64_t shifted = product >> 22;
            const int64_t step = signExtend48(shifted), doubleStep = signExtend48(wrap56(shifted * 2));

            // 2. the sample pointer for the 32 samples (a 48-bit value limited when stored), the block-end pointer clamped to
            //    the window's end; weights Y = frac / 2 and Yw = frac / 2 - $7fffff with the junk bit
            std::array<int32_t, blockLength> address{};
            std::array<uint32_t, blockLength> fraction{};
            int64_t even = wrap56(up24(s.pointer) + int64_t(uint32_t(s.fraction) & 0xffffff));
            int64_t odd = wrap56(even + step);
            for(size_t i = 0; i < blockLength; i += 2)
            {
                int32_t high = 0; uint32_t low = 0;
                limit48(even, high, low); address[i] = high; fraction[i] = low; even = wrap56(even + doubleStep);
                limit48(odd, high, low); address[i + 1] = high; fraction[i + 1] = low; odd = wrap56(odd + doubleStep);
            }
            if(even >= up24(int32_t(windowEnd))) even = up24(int32_t(windowEnd));
            const uint32_t junkEven = uint32_t((even >> 24) & 1), junkOdd = uint32_t((odd >> 24) & 1);
            s.pointer = highWord(even);
            s.fraction = wrap24(int64_t(lowWord(even)));
            WordBlock hit{};
            for(size_t i = 0; i < blockLength; ++i)
            {
                uint32_t halved = fraction[i] >> 1;
                if(i == 0) halved |= junkEven << 23;
                if(i == 1) halved |= junkOdd << 23;
                const int32_t weightNear = wrap24(int64_t(halved)), weightFar = wrap24(int64_t(halved) - 0x7fffff);
                const uint32_t at = uint32_t(address[i]) & 0xffffff;
                hit[i] = lim(mpy(weightFar, windowAt(tables, at)) - mpy(weightNear, windowAt(tables, at + 1)));
            }

            // 3. the rattle gate, the loss ramp and the dead flag decay (each from its old value); coupling c from DEC (the
            //    decay per 128 samples), k = c / sqrt 2, the loss coefficient g = 0.4 - 0.3 ramp
            s.lossRamp = lim(mpy(0x7f5c29, s.lossRamp));
            s.gate = lim(mpy(c.rdec, s.gate));
            s.gateFlag = lim(mpy(0x47ae14, s.gateFlag));
            const int32_t coupling = tables.decay[clampIndex(highWord(mpy(0x1e, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));
            const int32_t gain = lim(wrap56(up24(0x333333) + mpy(-0x266666, s.lossRamp)));

            // 4. hammer low-pass of the hit (HAMR), then the three line reads (delays fixed) through the loss low-pass (g)
            WordBlock hammer{};
            leakyOnePole(s.hammer, c.hamr, hit, hammer);
            std::array<WordBlock, lineCount> loss{};
            for(size_t line = 0; line < lineCount; ++line)
            {
                uint32_t read = moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]);
                WordBlock delayed{};
                for(size_t n = 0; n < blockLength; ++n) { delayed[n] = region.at(read); read = moduloAdd(read, 1); }
                leakyOnePole(s.loss[line], gain, delayed, loss[line]);
            }

            // 5. Fibonacci noise mod 2^24 (sixteen pairs), then its one-pole low-pass (pole 0.4, state y27)
            WordBlock noise{};
            int32_t last = 0, stale = 0;
            {
                uint32_t b = uint32_t(s.noiseFirst) & 0xffffff, x = uint32_t(s.noiseSecond) & 0xffffff;
                WordBlock raw{};
                for(size_t m = 0; m < blockLength / 2; ++m)
                {
                    const uint32_t previous = x;
                    b = (b + x) & 0xffffff;
                    raw[2 * m] = wrap24(int64_t(previous));
                    x = b;
                    raw[2 * m + 1] = wrap24(int64_t(x));
                    x = (previous + x) & 0xffffff;
                }
                s.noiseFirst = wrap24(int64_t(x));
                s.noiseSecond = wrap24(int64_t(b));
                last = wrap24(int64_t(b));
                int64_t acc = up24(s.noiseLowpass);
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int32_t filtered = lim(acc);
                    acc = wrap56(acc + up24(raw[n]));
                    acc = wrap56(acc + mpy(-0x266666, filtered));
                    noise[n] = filtered;
                    stale = filtered;
                }
                s.noiseLowpass = lim(acc);
            }

            // 6. the gate: fires when |last Fibonacci value| >= gate level, which also sets the (dead) flag. When it does not
            //    fire the amplitude is multiplied by the STALE register: the last low-passed noise sample of the block.
            int32_t gateTerm = stale;
            if(!(std::abs(int64_t(last)) < int64_t(s.gate))) { gateTerm = 0x7fffff; s.gateFlag = 0x7fffff; }
            const int32_t amplitude = lim(mpy(c.rvol, lim(mpy(s.gate, gateTerm))));
            const int32_t driveGain = lim(mpy(0x266666, amplitude)), busGain = lim(mpy(0x59999a, amplitude));
            WordBlock bus0{}, drive{};
            for(size_t n = 0; n < blockLength; ++n)
            {
                bus0[n] = lim(wrap56(up24(hit[n]) * 2 + mpy(busGain, noise[n])));
                drive[n] = lim(wrap56(up24(hammer[n]) + mpy(driveGain, noise[n])));
            }

            // 7. scattering junction (gain 0.99), written back at the write pointers (which advance 32 words); the lines'
            //    value streams are written line 3, line 1, line 2
            {
                constexpr int32_t junction = 0x7eb852;
                WordBlock line1{}, line2{}, line3{};
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const int64_t feed = mpy(drive[n], junction);
                    line2[n] = lim(wrap56(feed + mpy(half, loss[1][n]) + mpy(half, loss[2][n])));
                    line1[n] = lim(wrap56(feed - mpy(half, loss[1][n]) + mpy(half, loss[2][n])));
                    line3[n] = lim(wrap56(feed + mpy(coupling, loss[0][n])));
                }
                uint32_t write1 = uint32_t(s.writePointer[0]) & 0xffffff, write2 = uint32_t(s.writePointer[1]) & 0xffffff,
                         write3 = uint32_t(s.writePointer[2]) & 0xffffff;
                for(size_t n = 0; n < blockLength; ++n) { region.at(write3) = line3[n]; write3 = moduloAdd(write3, 1); }
                for(size_t n = 0; n < blockLength; ++n) { region.at(write1) = line1[n]; write1 = moduloAdd(write1, 1); }
                for(size_t n = 0; n < blockLength; ++n) { region.at(write2) = line2[n]; write2 = moduloAdd(write2, 1); }
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
                region.writeY20(line1[0]);
            }

            // 8. one-pole high-pass of the network output u = L1 + L2 + L3; bus = lim(bus0 + the high-pass output one sample late)
            WordBlock bus{};
            {
                int64_t acc = up24(s.highpass);
                int32_t previousInput = s.highpassInput, previousOutput = s.highpass;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    bus[n] = lim(wrap56(up24(bus0[n]) + up24(previousOutput)));
                    const int64_t sum = wrap56(up24(loss[1][n]) + up24(loss[2][n]) + up24(loss[0][n]));
                    const int32_t filtered = lim(acc);
                    acc = wrap56(acc - up24(previousInput));
                    acc = wrap56(acc + sum);
                    acc = wrap56(acc - mpy(filtered, s.highpassPole));
                    previousInput = lim(sum);
                    previousOutput = filtered;
                }
                s.highpassInput = previousInput;
                s.highpass = lim(acc);
            }

            // 9. eight modal resonators driven by hammer + rattle, added into the bus. Modes 0..3 follow the pitch word with the
            //    envelopes, modes 4..7 the static pitch word; the upper four gains are scaled by RING.
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], j < 4 ? pitchWord : c.ptch));
                const int32_t radius = tables.radius[clampIndex(highWord(mpy(modeRadiusScale[j], c.dec)))];
                const int32_t gainJ = j < 4 ? modeGain[j] : lim(mpy(c.ring, modeGain[j]));
                runMode(modalCoefficients(radius, taylorCosine(w), gainJ), s.modes[j], drive, bus);
            }
            out = bus;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

        // The product path (mdvoice::VoicePath::Float, the default): the same control path (envelopes, pointer, gate, coefficients as integer words, per
        // block) and the audio in float (fnaMdVoiceFloat.h); Exact renders processWords, the oracle.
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
            if(m_landing) { m_dsp.tens = m_cpu.tens; m_dsp.rvol = m_cpu.rvol; m_landing = false; }
            auto& s = m_state;
            auto& f = m_float;
            const Raw& c = m_dsp;

            // 1. pitch (integer control, as processWords)
            s.longEnvelope = lim(mpy(0x7f7cee, s.longEnvelope));
            s.shortEnvelope = lim(mpy(0x7c28f6, s.shortEnvelope));
            const int32_t scale = lim(wrap56(mpy(c.tens, s.longEnvelope) + mpy(c.hard, s.shortEnvelope) + up24(0x400000)));
            const int64_t product = wrap56(mpy(scale, c.ptch) * 2);
            const int32_t pitchWord = lim(product);
            const int64_t shifted = product >> 22;
            const int64_t step = signExtend48(shifted), doubleStep = signExtend48(wrap56(shifted * 2));

            // 2. the hit: exact pointer, float inverted linear interpolation (the junk bits of the first two weights kept)
            alignas(16) float hit[blockLength];
            {
                int64_t even = wrap56(up24(s.pointer) + int64_t(uint32_t(s.fraction) & 0xffffff));
                int64_t odd = wrap56(even + step);
                int32_t address[blockLength];
                uint32_t fraction[blockLength];
                for(size_t i = 0; i < blockLength; i += 2)
                {
                    int32_t high = 0; uint32_t low = 0;
                    limit48(even, high, low); address[i] = high; fraction[i] = low; even = wrap56(even + doubleStep);
                    limit48(odd, high, low); address[i + 1] = high; fraction[i + 1] = low; odd = wrap56(odd + doubleStep);
                }
                if(even >= up24(int32_t(windowEnd))) even = up24(int32_t(windowEnd));
                const uint32_t junkEven = uint32_t((even >> 24) & 1), junkOdd = uint32_t((odd >> 24) & 1);
                s.pointer = highWord(even);
                s.fraction = wrap24(int64_t(lowWord(even)));
                for(size_t i = 0; i < blockLength; ++i)
                {
                    uint32_t halved = fraction[i] >> 1;
                    if(i == 0) halved |= junkEven << 23;
                    if(i == 1) halved |= junkOdd << 23;
                    const float near = word(wrap24(int64_t(halved))), far = word(wrap24(int64_t(halved) - 0x7fffff));
                    const uint32_t at = uint32_t(address[i]) & 0xffffff;
                    hit[i] = sat(far * word(windowAt(tables, at)) - near * word(windowAt(tables, at + 1)));
                }
            }

            // 3. gate, ramp, coupling (integer control)
            s.lossRamp = lim(mpy(0x7f5c29, s.lossRamp));
            s.gate = lim(mpy(c.rdec, s.gate));
            s.gateFlag = lim(mpy(0x47ae14, s.gateFlag));
            const int32_t coupling = tables.decay[clampIndex(highWord(mpy(0x1e, c.dec)))];
            const int32_t half = lim(mpy(coupling, 0x5a827a));
            const int32_t gain = lim(wrap56(up24(0x333333) + mpy(-0x266666, s.lossRamp)));

            // 4. hammer low-pass, the three line reads through the loss low-pass
            alignas(16) float hammer[blockLength];
            alignas(16) float loss[lineCount][blockLength];
            mdvoice::leaky(f.hammer, word(c.hamr), hit, hammer);
            for(size_t line = 0; line < lineCount; ++line)
            {
                alignas(16) float delayed[blockLength];
                readLine(region, moduloAdd(uint32_t(s.writePointer[line]) & 0xffffff, s.readOffset[line]), delayed);
                mdvoice::leaky(f.loss[line], word(gain), delayed, loss[line]);
            }

            // 5. Fibonacci noise (exact integers), its one-pole low-pass in float
            alignas(16) float noise[blockLength];
            int32_t last = 0;
            {
                uint32_t b = uint32_t(s.noiseFirst) & 0xffffff, x = uint32_t(s.noiseSecond) & 0xffffff;
                alignas(16) float raw[blockLength];
                for(size_t m = 0; m < blockLength / 2; ++m)
                {
                    const uint32_t previous = x;
                    b = (b + x) & 0xffffff;
                    raw[2 * m] = word(wrap24(int64_t(previous)));
                    x = b;
                    raw[2 * m + 1] = word(wrap24(int64_t(x)));
                    x = (previous + x) & 0xffffff;
                }
                s.noiseFirst = wrap24(int64_t(x));
                s.noiseSecond = wrap24(int64_t(b));
                last = wrap24(int64_t(b));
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

            // 6. the gate (the stale register, the block's last low-passed noise sample, when it does not fire)
            float gateTerm = noise[blockLength - 1];
            if(!(std::abs(int64_t(last)) < int64_t(s.gate))) { gateTerm = mdvoice::maximum; s.gateFlag = 0x7fffff; }
            const float amplitude = word(c.rvol) * (word(s.gate) * gateTerm);
            const float driveGain = word(0x266666) * amplitude, busGain = word(0x59999a) * amplitude;
            alignas(16) float bus[blockLength], drive[blockLength];
            for(size_t n = 0; n < blockLength; ++n)
            {
                bus[n] = sat(2.0f * hit[n] + busGain * noise[n]);
                drive[n] = sat(hammer[n] + driveGain * noise[n]);
            }

            // 7. scattering junction (0.99), written back as words at the write pointers
            {
                const float junction = word(0x7eb852), h = word(half), cp = word(coupling);
                int32_t line1[blockLength], line2[blockLength], line3[blockLength];
                for(size_t n = 0; n < blockLength; ++n)
                {
                    const float feed = drive[n] * junction;
                    line2[n] = mdvoice::toWord(feed + h * loss[1][n] + h * loss[2][n]);
                    line1[n] = mdvoice::toWord(feed - h * loss[1][n] + h * loss[2][n]);
                    line3[n] = mdvoice::toWord(feed + cp * loss[0][n]);
                }
                const uint32_t write1 = writeLine(region, uint32_t(s.writePointer[0]) & 0xffffff, line1);
                const uint32_t write2 = writeLine(region, uint32_t(s.writePointer[1]) & 0xffffff, line2);
                const uint32_t write3 = writeLine(region, uint32_t(s.writePointer[2]) & 0xffffff, line3);
                s.writePointer = {int32_t(write1), int32_t(write2), int32_t(write3)};
                region.writeY20(line1[0]);
            }

            // 8. the high-pass of the network sum, one sample late (the original's first output of a block repeats its state)
            {
                const float pole = word(s.highpassPole);
                float acc = f.highpass, previousInput = f.highpassInput, previousOutput = f.highpass;
                for(size_t n = 0; n < blockLength; ++n)
                {
                    bus[n] = sat(bus[n] + previousOutput);
                    const float sum = loss[1][n] + loss[2][n] + loss[0][n];
                    const float filtered = sat(acc);
                    acc = acc - previousInput + sum - filtered * pole;
                    previousInput = sat(sum);
                    previousOutput = filtered;
                }
                mdvoice::flush(acc);
                f.highpassInput = previousInput;
                f.highpass = sat(acc);
            }

            // 9. eight modal resonators, coefficients from the integer control words
            for(size_t j = 0; j < modeCount; ++j)
            {
                const int32_t w = lim(mpy(modeFrequency[j], j < 4 ? pitchWord : c.ptch));
                const int32_t radius = tables.radius[clampIndex(highWord(mpy(modeRadiusScale[j], c.dec)))];
                const int32_t gainJ = j < 4 ? modeGain[j] : lim(mpy(c.ring, modeGain[j]));
                const auto m = modalCoefficients(radius, taylorCosine(w), gainJ);
                f.modes.a[j] = 1.0 + mdvoice::wordD(m.c1);
                f.modes.c0[j] = mdvoice::wordD(m.c0);
                f.modes.c2[j] = mdvoice::wordD(m.c2);
            }
            f.modes.run(drive, bus);
            for(size_t n = 0; n < blockLength; ++n) out[n] = sat(bus[n]) * kOutputLevel;
            if(m_heldBlocks > 0 && --m_heldBlocks == 0) m_landing = true;
            return true;
        }

    private:
        static int clampIndex(const int32_t index) { return index < 0 ? 0 : index > 511 ? 511 : int(index); }
        static int64_t signExtend48(const int64_t v) { return int64_t(uint64_t(v) << 16) >> 16; }
        // 32 words of a line from `read` on (modulo 512), as floats; 32 words written from `write` on, returns the advanced pointer.
        static void readLine(pim::DelayRegion& region, uint32_t read, float* out)
        {
            for(size_t n = 0; n < blockLength; ++n) { out[n] = mdvoice::word(region.at(read)); read = pim::moduloAdd(read, 1); }
        }
        static uint32_t writeLine(pim::DelayRegion& region, uint32_t write, const int32_t* words)
        {
            for(size_t n = 0; n < blockLength; ++n) { region.at(write) = words[n]; write = pim::moduloAdd(write, 1); }
            return write;
        }
        // The window word at an absolute address; the 240-word zero pad that follows it (and anything else) reads zero.
        static int32_t windowAt(const Tables& tables, const uint32_t address)
        {
            const uint32_t offset = (address & 0xffffff) - windowBase;
            return offset < windowLength ? tables.window[offset] : 0;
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
        // 487.9 732.6 769.3 Hz at PTCH 64, the radius-index scales and the gains round(2^23 h_j) for
        // h = -1 -.64 -.32 -.16 -.08 -.04 -.008 -.002.
        static constexpr std::array<int32_t, modeCount> modeFrequency{177474, 286832, 346159, 507407, 810804, 824664, 1238264, 1300295};
        static constexpr std::array<int32_t, modeCount> modeRadiusScale{13, 34, 37, 26, 21, 256, 256, 511};
        static constexpr std::array<int32_t, modeCount> modeGain{-8388608, -5368709, -2684355, -1342177, -671089, -335544, -67109, -16777};

        int32_t* slot(const unsigned index) { return const_cast<int32_t*>(std::as_const(*this).slot(index)); }
        [[nodiscard]] const int32_t* slot(const unsigned index) const
        {
            if(index == 0 || index > recordWordCount) return nullptr;
            if(index >= xSpace)
            {
                const unsigned offset = index - xSpace;
                if(offset == 0x11) return &m_state.pointer;
                if(offset >= 0x29 && offset <= 0x38) return &modeWord(m_state.modes[(offset - 0x29) / 2], (offset - 0x29) % 2 == 0 ? 0 : 2);
                return &m_spare[index];
            }
            switch(index)
            {
            case 1: return &m_dsp.ptch;
            case 2: return &m_dsp.dec;
            case 3: return &m_dsp.hard;
            case 4: return &m_dsp.hamr;
            case 5: return &m_dsp.tens;
            case 6: return &m_dsp.rvol;
            case 7: return &m_dsp.rdec;
            case 8: return &m_dsp.ring;
            case 0xf: return &m_state.longEnvelope;
            case 0x11: return &m_state.fraction;
            case 0x12: return &m_state.hammer;
            case 0x13: return &m_state.shortEnvelope;
            case 0x14: case 0x15: case 0x16: return &m_state.writePointer[index - 0x14];
            case 0x17: case 0x18: case 0x19: return &m_state.readOffset[index - 0x17];
            case 0x1b: return &m_state.reserved;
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
                if(index >= 0x29 && index <= 0x38 && (index - 0x29) % 2 == 0) return &modeWord(m_state.modes[(index - 0x29) / 2], 1);
                return &m_spare[index];
            }
        }
        static const int32_t& modeWord(const Mode& mode, const int which) { return which == 0 ? mode.high : which == 1 ? mode.low : mode.previous; }
        static int32_t& modeWord(Mode& mode, const int which) { return which == 0 ? mode.high : which == 1 ? mode.low : mode.previous; }

        // The float path's audio state (the control state stays in m_state).
        struct FloatState
        {
            float hammer = 0, highpass = 0, highpassInput = 0, noiseLowpass = 0;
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

    // FNA's default P-I-SD controls: the default knobs through the laws.
    inline PiSdCandidate::Raw defaultPiSdControls(const PiSdCandidate::Tables& tables)
    {
        PiSdCandidate::Raw raw;
        PiSdCandidate::fromKnobs(PiSdCandidate::defaultKnobs(), raw, tables);
        return raw;
    }
}
