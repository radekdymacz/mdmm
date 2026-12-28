#pragma once

#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-B2 (second bass drum) source, written from the arithmetic specified in docs/DSP-MD.md (TRX-B2 (analogue-model second bass drum) machine review): integer
    // words of 24 bits, 56-bit accumulators in int64, a limiter after every accumulate. Per 32-sample block, forever and
    // without a start sequence, it renders
    //   a 23-bit phase accumulator with a slow exponential pitch sweep,
    //   a four-quadrant piecewise waveshaper that indexes the sine table (the shaped phase is the table OFFSET),
    //   a bit-crusher (rounds to a power of two),
    //   a hold / decay amplitude section with an attack-limited gain,
    //   eight sparse Fibonacci impulses (the "tick") and a decaying click, mixed with the signal.
    //
    // The sine table (32768 words) is supplied through Tables, and the HOLD control law reads a 256-entry table of the
    // original (engine/romTables/, owner decision 2026-10-16) or FNA's own curve (fnaTrxB2Tables.h). No allocation, no
    // locks, no tables of its own.
    class TrxB2Candidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        static constexpr size_t holdTableLength = 256;
        static constexpr size_t parameterCount = 8;      // PTCH DEC RAMP HOLD TICK NOIS DIRT DIST
        static constexpr int32_t maximumShift = 39;      // the crusher shift the original was gated over (the CPU writer produces 0..23)
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. sine: 32768 signed 24-bit words; hold: the 256-entry HOLD law (used by the control law only).
        struct Tables
        {
            const int32_t* sine = nullptr;
            const int32_t* hold = nullptr;
            [[nodiscard]] bool valid() const { return sine != nullptr; }
        };

        // The 12 control words the CPU writes into the voice record, signed 24-bit (y1..yc), written together on every note and
        // every parameter change.
        struct Raw
        {
            int32_t inc = 0;          // y1 phase increment
            int32_t sweep0 = 0;       // y2 initial sweep value (latched at the trigger)
            int32_t decay2 = 0;       // y3 amplitude factor per sample once the hold has run out
            int32_t hold = 0;         // y4 hold factor per block
            int32_t g5 = 0, g6 = 0, g7 = 0, g8 = 0;   // y5..y8 shaper gains: g5, g7 <= 0, g6, g8 >= 0
            int32_t shift = 0;        // y9 crusher bits 0..39 (the writer: 0..23)
            int32_t rounding = 0;     // ya crusher rounding word, (1 << shift) >> 1 from the writer
            int32_t tick0 = 0;        // yb tick level (latched at the trigger)
            int32_t click0 = 0;       // yc click level (latched at the trigger)
        };

        // The per-voice DSP state, signed 24-bit words. The sweep factor and the tick decay (record words yd and y12) are the
        // constants $7fef9e and $75c28f set by init, and two record words (yf, y16) are never read by the render: none of them
        // is part of the state.
        struct State
        {
            int32_t sweep = 0;        // ye sweep value
            int32_t attack = 0;       // y10 attack increment ($0147ae after a trigger, 0 once the gain has reached 0.5)
            int32_t tickEnv = 0;      // y11 tick level
            int32_t impulseA = 0x12e70c, impulseB = 0x1914a5;   // y13, y14 Fibonacci pair
            int32_t env = 0;          // y15 gain state
            int32_t click = 0;        // y17 click state
            int32_t holdEnv = 0x7fffff;   // y18 hold envelope
            int32_t phase = 0;        // y19 phase, 23 bits
            bool operator==(const State& o) const
            {
                return sweep == o.sweep && attack == o.attack && tickEnv == o.tickEnv && impulseA == o.impulseA && impulseB == o.impulseB &&
                       env == o.env && click == o.click && holdEnv == o.holdEnv && phase == o.phase;
            }
        };
        static constexpr size_t stateWordCount = 9;
        static constexpr int32_t sweepFactor = 0x7fef9e, tickFactor = 0x75c28f;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            return validWord(r.inc) && validWord(r.sweep0) && validWord(r.decay2) && validWord(r.hold) && validWord(r.g5) && validWord(r.g6) &&
                   validWord(r.g7) && validWord(r.g8) && r.g5 <= 0 && r.g6 >= 0 && r.g7 <= 0 && r.g8 >= 0 && r.shift >= 0 && r.shift <= maximumShift &&
                   validWord(r.rounding) && validWord(r.tick0) && validWord(r.click0);
        }

        // ---- control laws (CPU writer, eight effective 14-bit words; nominal word = 128 * knob) ----
        // `hold` is the 256-entry HOLD law (original table or FNA's curve); each parameter owns a disjoint group of control words.
        static bool setWord(Raw& raw, size_t index, uint32_t w, const int32_t* hold)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0: raw.inc = int32_t((int64_t(trxArith::pitchCoefficient(uint32_t(v >> 7))) - 0x800) * 9 + 0x76e); break;     // PTCH
            case 1: raw.decay2 = int32_t(trxArith::decayCoefficient(uint32_t(((v * 3) >> 7) + 100))); break;                    // DEC
            case 2: raw.sweep0 = int32_t((76087 * v) >> 14); break;                                                              // RAMP
            case 3: raw.hold = hold[(v >> 6) & 0xff]; break;                                                                      // HOLD
            case 4: raw.click0 = int32_t((v << 8) & 0xffff00); break;                                                             // TICK
            case 5: raw.tick0 = int32_t((v << 9) & 0x1fffe00); break;                                                             // NOIS
            case 6:                                                                                                               // DIRT
            {
                const int64_t n = (24 * crushTable(uint32_t(v >> 7))) / 0x26d0b;      // truncating division of a positive number
                raw.shift = int32_t(n); raw.rounding = int32_t((int64_t(1) << n) >> 1);
                break;
            }
            default:                                                                                                              // DIST
            {
                const int64_t d = (v * v) >> 12;
                raw.g5 = int32_t(-60 * d - 0x8000); raw.g6 = int32_t(70 * d + 0x8000);
                raw.g7 = int32_t(-0x8000 - 50 * d); raw.g8 = int32_t(40 * d + 0x8000);
                break;
            }
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, const int32_t* hold)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], hold);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, const int32_t* hold)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, hold);
        }
        // FNA's defaults (not recovered): PTCH 64 (50 Hz), DEC 64, RAMP 40, HOLD 64, TICK 24, NOIS 24, DIRT 0, DIST 16.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 64, 40, 64, 24, 24, 0, 16}; }

        // ---- lifecycle ----
        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_controls = {};
            m_controls.g5 = -0x8000; m_controls.g6 = 0x8000; m_controls.g7 = -0x8000; m_controls.g8 = 0x8000;
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the impulse pair and the hold envelope are set, the sweep, attack, tick level, gain
        // state and phase are cleared; the click state is left alone.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.impulseA = 0x12e70c; s.impulseB = 0x1914a5; s.holdEnv = 0x7fffff;
            s.sweep = 0; s.attack = 0; s.tickEnv = 0; s.env = 0; s.phase = 0;
            return true;
        }
        // Trigger: sweep, tick and click levels are latched from the controls, the attack ramp and the hold envelope restart.
        // The phase and the gain state are kept (a retrigger continues the phase and climbs the gain from where it is).
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.sweep = m_controls.sweep0; s.attack = 0x0147ae; s.tickEnv = m_controls.tick0; s.click = m_controls.click0; s.holdEnv = 0x7fffff;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits and a phase outside 23 bits.
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.sweep, s.attack, s.tickEnv, s.impulseA, s.impulseB, s.env, s.click, s.holdEnv})
                if(!validWord(w)) return false;
            if(s.phase < 0 || s.phase > 0x7fffff) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared or when the sine
        // table is missing.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;
            std::array<int32_t, blockLength> phases{}, shaped{}, signal{}, impulses{};

            // 1. phase accumulator: increment plus the swept term; the sweep decays by a constant factor per sample
            {
                uint32_t p = uint32_t(s.phase) & 0xffffff;
                int32_t sweep = s.sweep;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    sweep = lim(mpy(sweepFactor, sweep));
                    p = (p + uint32_t(c.inc) + uint32_t(sweep)) & 0x7fffff;
                    phases[i] = int32_t(p);
                }
                s.sweep = sweep; s.phase = int32_t(p);
            }

            // 2. waveshaper: bits 22..21 of the phase choose the quadrant; the shaped value is the table offset (modulo 0x8000)
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t v = phases[i];
                int32_t gain, base;
                bool negate;
                int64_t offset;
                if(!(v & 0x400000))
                {
                    if(!(v & 0x200000)) { gain = c.g5; base = v; negate = true; offset = 0; }
                    else { gain = c.g6; base = v - 0x400000; negate = false; offset = 0x4000; }
                }
                else if(!(v & 0x200000)) { gain = c.g7; base = v - 0x400000; negate = true; offset = 0x4000; }
                else { gain = c.g8; base = v - 0x800000; negate = false; offset = 0x8000; }
                int64_t b = std::max<int64_t>(mpy(gain, base), up24(-0x1fff));
                if(negate) b = -b;
                b += up24(offset);
                const int32_t n = wrap24(b >> 24);
                shaped[i] = tables.sine[size_t(((n % 0x8000) + 0x8000) % 0x8000)];
            }

            // 3. bit-crusher: floor((s + rounding) / 2^shift) * 2^shift
            for(size_t i = 0; i < blockLength; ++i)
            {
                int64_t a = up24(int64_t(shaped[i]) + c.rounding);
                const unsigned n = unsigned(c.shift) & 0x3f;
                int64_t b = (a >> n) & ~int64_t(0xffffff);
                a = wrap56(uint64_t(b) << n);
                signal[i] = lim(a);
            }

            // 4. eight sparse Fibonacci impulses, one every fourth sample; the pair advances by eight values per block
            {
                uint32_t b1 = uint32_t(s.impulseA) & 0xffffff, x1 = uint32_t(s.impulseB) & 0xffffff, x0;
                size_t k = 0;
                for(int n = 0; n < 7; ++n)
                {
                    b1 = (b1 + x1) & 0xffffff; x0 = x1;
                    impulses[k] = wrap24(b1);
                    k += 4;
                    x1 = b1; b1 = x0;
                }
                b1 = (b1 + x1) & 0xffffff;
                s.impulseA = wrap24(x1); s.impulseB = wrap24(b1);
                impulses[k] = wrap24(b1);
            }

            // 5. envelopes: the tick level, the hold envelope, and the attack-limited gain applied to the crushed signal
            s.tickEnv = lim(mpy(tickFactor, s.tickEnv));
            {
                const int64_t held = mpy(c.hold, s.holdEnv);
                s.holdEnv = lim(held);
                int32_t factor = 0x7ffff8;                         // 0.99999905 per sample while the hold lasts
                if(held - up24(0x147ae) < 0) factor = c.decay2;     // the decay factor once the hold envelope has fallen below 0.01
                int32_t gain = s.env;
                int64_t attack = up24(s.attack);
                for(size_t i = 0; i < blockLength; ++i)
                {
                    int64_t b = mpy(gain, factor) + attack;
                    if(b - up24(0x400000) >= 0) attack = 0;       // the linear attack stops when the gain reaches 0.5
                    gain = lim(b);
                    signal[i] = lim(mpy(signal[i], gain));
                }
                s.env = gain; s.attack = lim(attack);
            }

            // 6. mix: the signal, a one-pole decaying click (x8) and the impulses scaled by the tick level
            {
                int32_t click = s.click;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    int64_t a = mpy(click, 0x733333);
                    int64_t b = up24(signal[i]);
                    click = lim(a);
                    b += wrap56(uint64_t(a) << 3);
                    b += mpy(impulses[i], s.tickEnv);
                    output[i] = lim(b);
                }
                s.click = click;
            }
            return true;
        }

        // Float output: word / 2^23. Same as processWords.
        bool processBlock(const Tables& tables, Block& output)
        {
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

    private:
        // T3(i) = round(32767 * ln(1 + i)), i = 0..127: the crusher law's table (an analytic candidate, 128 of 128 entries reproduced).
        static int64_t crushTable(uint32_t index) { return int64_t(std::llround(32767.0 * std::log(1.0 + double(index)))); }
        static int64_t wrap56(uint64_t v) { return int64_t(v << 8) >> 8; }

        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
