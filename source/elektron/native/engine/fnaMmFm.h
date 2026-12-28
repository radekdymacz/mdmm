#pragma once

#include <cstddef>

#include "fnaMmDsp.h"

// Independent integer implementations of the Monomachine "FM+" family (FM+-STAT, FM+-PAR, FM+-DYN, ABI ids 75..77),
// written from the arithmetic recovered from the OS 1.32B DSP routines (docs/MACHINES.md (FM+ machines (Monomachine) DSP review)). Words are signed 24 bit,
// accumulators 56 bit (fnaMmDsp.h). The voices are block processors: every call renders 32 output words from the
// record (control words + state) and the pitch accumulator the dispatcher hands over. They own no allocation and take
// no locks.
namespace fna::mm
{
    // Read-only tables of the FM+ routines. `sine` has 8192 words; indexes wrap (the original addresses it modulo 8192).
    struct FmTables
    {
        const int32_t* sine = nullptr;     // 8192 words, signed
        const int32_t* ratio = nullptr;    // operator frequency ratios, 24 entries (index = (knob word + 0x8000) * 24 / 2^23)
        const int32_t* tone = nullptr;     // one-pole coefficients, 128 entries (index = TONE knob word >> 16)
        const int32_t* decay = nullptr;    // FM+-DYN envelope decay factors, 129 entries (index 0..128)
        const float* sineF = nullptr;      // the float voices' sine (fnaMmFmFloat.h): 8192 (value, next - value) pairs as fractions; null: the integer voices
        [[nodiscard]] bool valid() const { return sine && ratio && tone && decay; }
    };

    namespace fmop
    {
        constexpr uint32_t sineBase = 0x14a000;

        // y:(r6+offset) pair helpers
        inline Acc recPair(const YRecord& r, const int offset) { return pair(r[offset], r[offset + 1]); }
        inline void putPair(YRecord& r, const int offset, const Acc a) { r[offset] = high(a); r[offset + 1] = low(a); }

        inline int32_t sineAt(const FmTables& t, const int32_t address) { return t.sine[uint32_t(address - int32_t(sineBase)) & 8191]; }

        // 24 steps from a 7-bit knob word: x0 = limit(word + 0x8000); index = high(0x18 * x0 * 2).
        inline int32_t ratioOf(const FmTables& t, const int32_t word)
        {
            const int32_t x0 = limit(atHigh(word) + atHigh(0x8000));
            return t.ratio[uint32_t(high(mpy(0x18, x0)))];
        }
        inline int32_t toneOf(const FmTables& t, const int32_t knobWord) { return t.tone[uint32_t(limit(shiftRight(atHigh(knobWord), 16)))]; }

        // Phase accumulator stage with a linearly interpolated frequency: 32 sample addresses (high:low of the phase
        // before each step, offset by the sine base) are stored as 32 X:Y pairs at `store`.
        // b = phase (kept offset by sineBase), a = frequency now, step = per-sample frequency change.
        inline void phaseRamp(Scratch& s, const uint32_t store, Acc& frequency, const Acc step, Acc& phase)
        {
            for(uint32_t k = 0; k < 32; ++k)
            {
                frequency = wrap56(frequency + step);
                const Long l = limitLong(phase);
                s.x[store + k] = l.high;
                s.y[store + k] = l.low;
                phase = wrap56(phase + frequency);
                phase = andHigh(phase, 0x1fff);
                phase = wrap56(phase + atHigh(int32_t(sineBase)));
            }
        }

        // Linear interpolation of the sine between the stored address and the next entry, scaled by 2^-shift,
        // 32 stored (address, fraction) pairs from `pairs`. Result words are limit()ed accumulator highs.
        inline int32_t interpolate(const FmTables& t, const Scratch& s, const uint32_t index, const int extraShift)
        {
            const int32_t address = s.x[index];
            const int32_t frac = s.y[index];
            const int32_t x1 = sineAt(t, address);
            const int32_t x0 = sineAt(t, address + 1);
            Acc a = mpysu(-int64_t(x1), frac);
            a = wrap56(a + atHigh(x1));
            a = wrap56(a + atHigh(x1));
            a = wrap56(a + mpysu(x0, frac));
            a = shiftRight(a, 1 + extraShift);
            return limit(a);
        }

        // y(k) = x(k) - x(k-1) on a Y buffer with its last input word kept in `previous`.
        inline void differentiate(Scratch& s, const uint32_t base, int32_t& previous)
        {
            int32_t x0 = previous;
            for(uint32_t k = 0; k < 32; ++k)
            {
                const int32_t word = s.y[base + k];
                s.y[base + k] = limit(atHigh(word) - atHigh(x0));
                x0 = word;
            }
            previous = x0;
        }

        // One-pole low pass with the output delayed by one sample: out(k) = state(k-1); state += 2c(in(k) - out(k)).
        // The state is the limited accumulator high only (the low word is lost between blocks).
        inline void tonePole(int32_t* in, int32_t* out, int32_t& stateWord, const int32_t coefficient)
        {
            Acc a = atHigh(stateWord);
            int32_t x0 = in[0];
            for(uint32_t k = 0; k < 32; ++k)
            {
                const int32_t x1 = limit(a);
                out[k] = x1;
                a = wrap56(a + mpy(x0, coefficient));
                a = wrap56(a - mpy(x1, coefficient));
                x0 = k + 1 < 32 ? in[k + 1] : 0;
            }
            stateWord = limit(a);
        }

        // The shared tail of the FM+ voices: two fixed two-sample-interleaved recursions over the signal in X $e0..$ff
        // (eight record words from `base`: two history words per filter, then the two filters' states), then a half-rate decimation. See docs/MACHINES.md (FM+ machines (Monomachine) DSP review) "Reconstruction".
        inline void reconstruct(YRecord& r, Scratch& s, const int base)
        {
            {
                s.x[0xde] = r[base];
                s.x[0xdf] = r[base + 1];
                const int32_t x1c = 0xcfce3, y0c = 0x2bc9ca;
                int32_t y1 = r[base + 4];
                Acc b = atHigh(r[base + 5]);
                uint32_t r4 = 0x1e, r0 = 0xde, r1 = 0xe0;
                int32_t x0 = s.x[r1++];
                Acc a = atHigh(s.x[r0++]);
                for(int i = 0; i < 16; ++i)
                {
                    // mac y0,x0,a   x:(r1)+,x0   y1,y:(r4)+
                    { const Acc na = wrap56(a + mpy(y0c, x0)); s.y[r4++] = y1; x0 = s.x[r1++]; a = na; }
                    // mac -y1,y0,a  x:(r0)+,b    b,y1
                    { const Acc na = wrap56(a - mpy(y1, y0c)); const int32_t ny1 = limit(b); b = atHigh(s.x[r0++]); y1 = ny1; a = na; }
                    // mac x1,x0,b   x:(r1)+,x0   y1,y:(r4)+
                    { const Acc nb = wrap56(b + mpy(x1c, x0)); s.y[r4++] = y1; x0 = s.x[r1++]; b = nb; }
                    // mac -y1,x1,b  x:(r0)+,a    a,y1
                    { const Acc nb = wrap56(b - mpy(y1, x1c)); const int32_t ny1 = limit(a); a = atHigh(s.x[r0++]); y1 = ny1; b = nb; }
                }
                s.y[r4++] = y1;
                s.y[r4++] = limit(b);
                r[base + 4] = y1;
                r[base + 5] = limit(b);
                r[base] = limit(a);
                x0 = s.x[r0++];
                r[base + 1] = x0;
            }
            {
                uint32_t r4 = 0x1e, r5 = 0x20, r0 = 0x1e;
                s.y[r4++] = r[base + 2];
                s.y[r4--] = r[base + 3];
                const int32_t y1c = 0x4e63df, x0c = 0x6f0f12;
                int32_t x1 = r[base + 6];
                Acc b = atHigh(r[base + 7]);
                int32_t y0 = s.y[r5++];
                Acc a = atHigh(s.y[r4++]);
                for(int i = 0; i < 16; ++i)
                {
                    // mac y0,x0,a   x1,x:(r0)+   y:(r5)+,y0
                    { const Acc na = wrap56(a + mpy(y0, x0c)); s.x[r0++] = x1; y0 = s.y[r5++]; a = na; }
                    // mac -x1,x0,a  b,x1         y:(r4)+,b
                    { const Acc na = wrap56(a - mpy(x1, x0c)); const int32_t nx1 = limit(b); b = atHigh(s.y[r4++]); x1 = nx1; a = na; }
                    // mac y1,y0,b   x1,x:(r0)+   y:(r5)+,y0
                    { const Acc nb = wrap56(b + mpy(y1c, y0)); s.x[r0++] = x1; y0 = s.y[r5++]; b = nb; }
                    // mac -y1,x1,b  a,x1         y:(r4)+,a
                    { const Acc nb = wrap56(b - mpy(y1c, x1)); const int32_t nx1 = limit(a); a = atHigh(s.y[r4++]); x1 = nx1; b = nb; }
                }
                s.x[r0++] = x1;
                s.x[r0++] = limit(b);
                r[base + 6] = x1;
                r[base + 7] = limit(b);
                r[base + 2] = limit(a);
                r[base + 3] = s.y[r4++];
            }
        }

        // Half-rate decimation: the sum of four neighbours at X $20..$3f gives 16 words (Y $20..$2f), each doubled
        // (sample and hold) into the 32 output words.
        inline void decimate(Scratch& s, std::array<int32_t, 32>& out)
        {
            uint32_t r0 = 0x20, r4 = 0x1f;
            const int32_t y0 = 0x400000;   // move #$40,y0: a short immediate is left-aligned
            Acc a = 0, b = 0;
            int32_t x0 = s.x[r0++];
            for(int i = 0; i < 8; ++i)
            {
                a = mpy(y0, x0); x0 = s.x[r0++];
                { const Acc na = wrap56(a + mpy(y0, x0)); s.y[r4++] = limit(b); x0 = s.x[r0++]; a = na; }
                b = mpy(y0, x0); x0 = s.x[r0++];
                { const Acc nb = wrap56(b + mpy(y0, x0)); s.y[r4++] = limit(a); x0 = s.x[r0++]; b = nb; }
            }
            s.y[r4++] = limit(b);
            for(uint32_t i = 0; i < 8; ++i)
            {
                const int32_t p = limit(shiftRight(atHigh(s.y[0x20 + 2 * i]), 1));
                const int32_t q = limit(shiftRight(atHigh(s.y[0x21 + 2 * i]), 1));
                out[4 * i] = p; out[4 * i + 1] = p; out[4 * i + 2] = q; out[4 * i + 3] = q;
            }
        }
    }

    // Common surface: record, scratch, lifecycle.
    template<class Derived> class FmVoice
    {
    public:
        static constexpr size_t blockLength = 32;
        using WordBlock = std::array<int32_t, blockLength>;

        YRecord& record() { return m_record; }
        [[nodiscard]] const YRecord& record() const { return m_record; }
        // The knob words the CPU writes: p0..p7 at r6+4 .. r6+0x0b.
        void setKnobWord(const size_t index, const int32_t word) { m_record[4 + int(index)] = word; }

    protected:
        YRecord m_record{};
        Scratch m_scratch{};
    };
}
