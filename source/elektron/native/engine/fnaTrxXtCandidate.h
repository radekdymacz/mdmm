#pragma once

#include "fnaTrxArith.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent TRX-XT (kick / tom) and TRX-XC (conga) source, written from the arithmetic specified in
    // docs/DSP-MD.md (TRX-XT (analogue-model tom / kick) machine review) and docs/DSP-MD.md (TRX-XC (analogue-model conga) machine review) (one routine with two start sequences and two control writers):
    // integer words of 24 bits, 56-bit accumulators in int64, a limiter after every accumulate. Per 32-sample
    // block it renders, after a trigger, a three-block start sequence (a fade of the last output, then the two
    // halves of a 64-sample ROM pulse), and then a voice that runs forever (also while silent): one sine
    // oscillator with an exponential pitch sweep, a per-sample exponential amplitude envelope and a slewing
    // clipper (the same family as TRX-BD's).
    //
    // TRX-XC differs only in the start sequence (the fade, a block of silence, one 32-sample pulse) and in two
    // control laws (PTCH one octave higher, DEC another multiplier).
    //
    // The sine table (32768 words) and the pulse (XT 64 words, XC 32 words) are supplied through Tables, so the
    // same arithmetic runs with the original window (engine/romTables/, owner decision 2026-10-16) and with
    // FNA's own pulse (fnaTrxXtTables.h). No allocation, no locks, no tables of its own.
    //
    // Quirk kept on purpose (bit-exact mode): inside the oscillator loop the original reuses a data register, so
    // from the second sample of a block the low 24 bits of the phase increment are the previous sine sample.
    class TrxXtCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t sineLength = 32768;
        enum class Variant : uint8_t { Xt, Xc };
        static constexpr size_t windowLength = 64;           // XT: two blocks of 32
        static constexpr size_t windowLengthXc = 32;         // XC: one block
        static constexpr size_t parameterCount = 7;          // PTCH DEC RAMP RDEC DAMP DIST DTYP
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Borrowed. sine: 32768 signed 24-bit words; window: 64 (XT) or 32 (XC) signed 24-bit words.
        struct Tables
        {
            const int32_t* sine = nullptr;
            const int32_t* window = nullptr;
            [[nodiscard]] bool valid() const { return sine && window; }
        };

        // The control words the CPU writes into the voice record, signed 24-bit (y1..y7), and the two words it
        // writes only together with a note (y8 and y9): the start level of the envelope and the pulse gain.
        struct Raw
        {
            int32_t dec = 0;          // y1 per-sample envelope factor
            int32_t pitch = 0;        // y2 oscillator increment word (increment = pitch << 18)
            int32_t rampK = 0;        // y3 sweep depth
            int32_t thrHi = 0x7fffff; // y4 clip threshold, upper
            int32_t thrLo = -0x7fffff;// y5 clip threshold, lower
            int32_t step = 0;         // y6 slew step per clipped sample
            int32_t rampD = 0;        // y7 sweep decay per block
            int32_t envStart = 0;     // y8 as written by a note: the envelope's start level
            int32_t windowGain = 0;   // y9 as written by a note: the gain of the pulse
        };

        // The whole per-voice DSP state, signed 24-bit words.
        struct State
        {
            int32_t env = 0;          // y8 envelope level (the CPU writes the start level, the DSP decays it)
            int32_t windowGain = 0;   // y9 pulse gain (written by the CPU with a note)
            int32_t ramp = 0;         // ya sweep state
            int32_t counter = 0;      // yb blocks left of the start sequence, 3..0
            int32_t slewHi = 0, slewLo = 0;    // yc, yd slew states
            int32_t phaseHi = 0, phaseLo = 0;  // ye:yf oscillator phase
            int32_t last = 0;         // y10 last output of the main path
            bool operator==(const State& o) const
            {
                return env == o.env && windowGain == o.windowGain && ramp == o.ramp && counter == o.counter &&
                       slewHi == o.slewHi && slewLo == o.slewLo && phaseHi == o.phaseHi && phaseLo == o.phaseLo && last == o.last;
            }
        };
        static constexpr size_t stateWordCount = 9;

        static constexpr int32_t minimumWord = trxArith::minimumWord, maximumWord = trxArith::maximumWord;
        static bool validWord(int64_t w) { return trxArith::validWord(w); }
        static bool validControls(const Raw& r)
        {
            return validWord(r.dec) && validWord(r.pitch) && validWord(r.rampK) && validWord(r.thrHi) && validWord(r.thrLo) &&
                   validWord(r.step) && validWord(r.rampD) && validWord(r.envStart) && validWord(r.windowGain);
        }

        // ---- control laws (CPU writer, seven effective 14-bit words; nominal word = 128 * knob) ----
        // Each parameter owns a disjoint group of control words, so one can change on its own.
        static bool setWord(Raw& raw, size_t index, uint32_t w, Variant variant = Variant::Xt)
        {
            if(index >= parameterCount || w > 16383) return false;
            const int64_t v = w;
            switch(index)
            {
            case 0: // PTCH
            {
                // XT: q = (w >> 6) + $60, shifted by q >> 7; XC: q = w >> 6, shifted by (q >> 7) + 1
                const int64_t q = variant == Variant::Xt ? (v >> 6) + 0x60 : v >> 6;
                const int64_t shift = variant == Variant::Xt ? (q >> 7) : (q >> 7) + 1;
                raw.pitch = int32_t(int64_t(trxArith::pitchCoefficient(uint32_t(q & 127))) << shift);
                break;
            }
            case 1: raw.dec = int32_t(trxArith::decayCoefficient(uint32_t(((v * (variant == Variant::Xt ? 0x37 : 0x28)) >> 12) + 200))); break;   // DEC
            case 2: raw.rampK = int32_t((v + 3) >> 6); break;                                                    // RAMP
            case 3: raw.rampD = int32_t(v * 15 + 0x7c2035); break;                                               // RDEC
            case 4: raw.envStart = int32_t(0x7fffff - (v << 8)); raw.windowGain = int32_t((v << 8) + 0x400000); break;   // DAMP
            case 5: raw.thrHi = int32_t(0x7fffff - v * 0x180); raw.thrLo = int32_t(v * 0x180 - 0x7fffff); break;   // DIST
            default: raw.step = int32_t(((v * v) >> 13) & ~int64_t(1)); break;                                   // DTYP
            }
            return true;
        }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out, Variant variant = Variant::Xt)
        {
            for(auto word : words) if(word > 16383) return false;
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) setWord(next, i, words[i], variant);
            out = next;
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out, Variant variant = Variant::Xt)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out, variant);
        }
        // FNA's defaults (not recovered): PTCH 48 (XT about 130 Hz, XC about 155 Hz), DEC 72, RAMP 56, RDEC 48,
        // DAMP 16, DIST 24, DTYP 48.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {48, 72, 56, 48, 16, 24, 48}; }
        static Raw defaultControls(Variant variant = Variant::Xt)
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw, variant);
            return raw;
        }

        // ---- lifecycle ----
        bool prepare(double sampleRate, Variant variant = Variant::Xt)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {};
            m_variant = variant;
            m_controls = defaultControls(variant);
            m_prepared = true;
            return true;
        }
        [[nodiscard]] Variant variant() const { return m_variant; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        // Machine-change initialisation: the original routine is a bare return, nothing changes.
        bool initSeeds() { return m_prepared; }
        // The CPU's note upload: the envelope is set (not added) to the start level and the pulse gain to its
        // note value, so a retrigger on a ringing note restarts the envelope from the DAMP level. A parameter
        // change does not do this. The engine calls it with the controls current at the note.
        bool latchNote()
        {
            if(!m_prepared) return false;
            m_state.env = m_controls.envStart;
            m_state.windowGain = m_controls.windowGain;
            return true;
        }
        // The DSP trigger: three start blocks, sweep and phase restart, the clip thresholds are latched into
        // the slew states. The envelope and the pulse gain are not touched (latchNote does that).
        bool trigger()
        {
            if(!m_prepared) return false;
            auto& s = m_state;
            s.counter = 3; s.ramp = 0x7ffcb9;
            s.phaseHi = s.phaseLo = 0;
            s.slewHi = m_controls.thrHi; s.slewLo = m_controls.thrLo;
            return true;
        }
        [[nodiscard]] const State& state() const { return m_state; }
        // Testing/continuation seam. Rejects words outside 24 bits and a start counter outside 0..3 (the phase
        // integer part is a full word: the original masks it to 15 bits at every table lookup).
        bool setState(const State& s)
        {
            if(!m_prepared) return false;
            for(const int32_t w : {s.env, s.windowGain, s.ramp, s.slewHi, s.slewLo, s.phaseLo, s.last})
                if(!validWord(w)) return false;
            if(s.counter < 0 || s.counter > 3 || !validWord(s.phaseHi)) return false;
            m_state = s;
            return true;
        }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared or
        // when the tables are incomplete.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            using namespace trxArith;
            if(!m_prepared || !tables.valid()) return false;
            auto& s = m_state;
            const Raw& c = m_controls;

            if(s.counter != 0)
            {
                --s.counter;
                if(s.counter == 0)          // third block: XT the second half of the pulse, XC the (only) pulse
                {
                    const int32_t* pulse = m_variant == Variant::Xt ? tables.window + blockLength : tables.window;
                    for(size_t i = 0; i < blockLength; ++i) output[i] = lim(mpy(pulse[i], s.windowGain));
                }
                else if(s.counter == 1)     // second block: XT the first half of the pulse, XC silence
                {
                    for(size_t i = 0; i < blockLength; ++i) output[i] = m_variant == Variant::Xt ? lim(mpy(tables.window[i], s.windowGain)) : 0;
                }
                else                        // first block: fade of the last output of the main path
                {
                    int32_t x = s.last;
                    for(auto& out : output) { x = lim(mpy(x, 0x733333)); out = x; }
                }
                return true;
            }

            // oscillator: the increment is the pitch word plus the swept ramp; the sweep decays once per block
            const int64_t increment = (int64_t(c.pitch) << 18) + mpy(s.ramp, c.rampK);
            s.ramp = lim(mpy(s.ramp, c.rampD));
            constexpr uint64_t mask48 = (uint64_t(1) << 48) - 1;
            const uint64_t incrementHigh = (uint64_t(increment) >> 24) & 0xffffff;
            uint32_t incrementLow = uint32_t(increment) & 0xffffff;
            uint64_t phase = (uint64_t(uint32_t(s.phaseHi) & 0xffffff) << 24) | (uint32_t(s.phaseLo) & 0xffffff);
            std::array<int32_t, blockLength> x{};
            for(size_t i = 0; i < blockLength; ++i)
            {
                phase &= ~(uint64_t(0xff8000) << 24);
                x[i] = tables.sine[(phase >> 24) & 0x7fff];
                phase = (phase + ((incrementHigh << 24) | incrementLow)) & mask48;
                incrementLow = uint32_t(x[i]) & 0xffffff;      // the register reuse of the original (see the class comment)
            }
            s.phaseHi = wrap24(int64_t(phase >> 24));
            s.phaseLo = wrap24(int64_t(phase & 0xffffff));

            // per-sample amplitude envelope
            {
                int32_t e = s.env;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t value = mpy(e, x[i]);
                    const int64_t next = mpy(e, c.dec);
                    x[i] = lim(value);
                    e = lim(next);
                }
                s.env = e;
            }

            // slewing clipper: the output is the inverted sine inside the thresholds, a slewed level outside
            {
                int32_t hi = s.slewHi, lo = s.slewLo;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int64_t b = -up24(x[i]);
                    int64_t o;
                    if(b >= up24(c.thrHi)) { o = up24(int64_t(hi) - c.step); lo = c.thrLo; hi = lim(o); }
                    else if(b <= up24(c.thrLo)) { o = up24(int64_t(lo) + c.step); hi = c.thrHi; lo = lim(o); }
                    else o = b;
                    output[i] = lim(o);
                }
                s.slewHi = hi; s.slewLo = lo;
            }
            s.last = output[blockLength - 1];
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
        Raw m_controls{};
        State m_state{};
        Variant m_variant = Variant::Xt;
        bool m_prepared = false;
    };
}
