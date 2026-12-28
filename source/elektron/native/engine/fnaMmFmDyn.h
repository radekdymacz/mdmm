#pragma once

#include "fnaMmFm.h"

namespace fna::mm
{
    // FM+-DYN (descriptor 10, ABI id 77). Knobs: 1FRQ 1FEN 1VOL 1VEN 2FRQ 2ENV 2FB TUNE (words r6+4..r6+0x0b).
    // Operator 1 has a decaying pitch envelope (1FEN) and a decaying feed-forward amount (1VEN, 1VOL); operator 2 is a
    // squared-frequency modulator with feedback (2FB); the carrier at the base frequency is phase-modulated by their sum.
    class FmDyn : public FmVoice<FmDyn>
    {
    public:
        // init: zero y11..y2a; the three phase accumulators start at the sine base.
        void init()
        {
            YRecord& r = m_record;
            for(int o = 0x11; o <= 0x2a; ++o) r[o] = 0;
            for(const int o : {0x10, 0x14, 0x18}) r[o] = int32_t(fmop::sineBase);
        }
        // trigger: operator 2's amplitude level to full scale; the pitch-envelope start (y2e) and the 1VEN level (y2c)
        // are derived from the knobs.
        void trigger()
        {
            YRecord& r = m_record;
            r[0x2d] = wordMax;
            Acc a = atHigh(r[7]) - atHigh(0x400000);
            const int32_t x0 = r[6];
            const int32_t x1 = limit(a);
            Acc b = mpy(x1, x0);
            const bool negative = a < 0;
            const int32_t bx0 = limit(b);
            if(negative) a = atHigh(bx0);
            a = shiftLeft(a, 2);
            b = atHigh(r[5]) - atHigh(0x400000);
            r[0x2c] = limit(a);
            const bool bNegative = b < 0;
            if(bNegative) b = shiftRight(b, 1);
            const int32_t y0 = limit(b);
            if(b < 0) b = -b;
            const int32_t y1 = limit(b);
            r[0x2e] = limit(mpy(y1, y0));
        }

        // Decay-table index from a knob: 0x80 - |knob - 0.5| / 2^15, in high-word units.
        static int32_t envelopeIndex(const int32_t knobWord)
        {
            Acc b = shiftRight(atHigh(knobWord) - atHigh(0x400000), 15);
            if(b < 0) b = -b;
            return limit(atHigh(0x80) - b);
        }

        void render(const FmTables& t, const Pitch pitch, WordBlock& out)
        {
            YRecord& r = m_record;
            Scratch& s = m_scratch;
            const Long base = limitLong(mul48(0xbe37c, pitch.high, pitch.low));
            const Acc baseFrequency = pair(base.high, base.low);

            // Operator 1: the base frequency plus the decaying pitch envelope, times the 1FRQ word.
            {
                const int32_t index = envelopeIndex(r[5]);
                Acc b = mpy(-int64_t(t.decay[uint32_t(index)]), r[0x2e]);
                r[0x2e] = limit(b);
                b = shiftRight(b, 12);
                const Acc a = wrap56(baseFrequency + b);
                const int32_t x0 = limit(atHigh(r[4]) > atHigh(0x7effff) ? atHigh(wordMax) : atHigh(r[4]));
                const Acc target = shiftLeft(mul48(x0, high(a), low(a)), 1);
                const Acc old = fmop::recPair(r, 0x12);
                fmop::putPair(r, 0x12, target);
                const Acc step = shiftRight(wrap56(target - old), 5);
                Acc frequency = old;
                Acc phase = fmop::recPair(r, 0x10);
                fmop::phaseRamp(s, 0x20, frequency, pair(high(step), low(step)), phase);
                fmop::putPair(r, 0x10, phase);
            }
            for(uint32_t k = 0; k < 32; ++k) s.y[0x80 + k] = fmop::interpolate(t, s, 0x20 + k, 0);
            fmop::differentiate(s, 0x80, r[0x1c]);
            fmop::tonePole(&s.y[0x80], &s.y[0x80], r[0x2a], 0x400000);
            // The 1VEN level decays by the table; 1VOL plus the level above half scale sets the feed-forward amount.
            {
                const int32_t index = envelopeIndex(r[7]);
                const Acc a = mpy(-int64_t(t.decay[uint32_t(index)]), r[0x2c]);
                r[0x2c] = limit(a);
                Acc b = wrap56(atHigh(r[6]) + a);
                b = wrap56(b - atHigh(0x400000));
                const int32_t y1 = b < 0 ? 0 : limit(b);
                int32_t x0 = r[0x20];
                for(uint32_t k = 0; k < 32; ++k)
                {
                    const int32_t x1 = s.y[0x80 + k];
                    Acc acc = shiftLeft(mpy(x0, y1), 4);
                    acc = wrap56(acc + atHigh(x1));
                    s.y[0x80 + k] = limit(acc);
                    x0 = x1;
                }
                r[0x20] = x0;
            }

            // Operator 2: frequency = knob^2 * 4 * base; self-feedback like the STAT modulator.
            {
                const int32_t x0 = limit(atHigh(r[8]) > atHigh(0x7effff) ? atHigh(wordMax) : atHigh(r[8]));
                const int32_t squared = limit(mpy(x0, x0));
                const Acc f = shiftLeft(mul48(squared, high(baseFrequency), low(baseFrequency)), 2);
                const Acc frequency = pair(high(f), low(f));
                Acc b = fmop::recPair(r, 0x14);
                const int32_t gain = limit(shiftRight(atHigh(r[0xa]), 11));
                Acc a = fmop::recPair(r, 0x1e);
                for(uint32_t k = 0; k < 32; ++k)
                {
                    b = wrap56(b + frequency);
                    b = wrap56(b + a);
                    b = andHigh(b, 0x1fff);
                    b = wrap56(b + atHigh(int32_t(fmop::sineBase)));
                    const int32_t address = high(b);
                    b = wrap56(b - a);
                    const int32_t sine = fmop::sineAt(t, address);
                    a = mpy(sine, gain);
                    s.y[0xc0 + k] = sine;
                }
                fmop::putPair(r, 0x14, b);
                fmop::putPair(r, 0x1e, a);
            }
            fmop::differentiate(s, 0xc0, r[0x1d]);
            fmop::tonePole(&s.y[0xc0], &s.y[0xc0], r[0x2b], 0x400000);

            // Weighted sum of the two operators (operator 1 by 1VOL and its level, operator 2 by 2ENV and its decay level).
            {
                Acc a = wrap56(mpy(r[6], r[6]) + atHigh(r[0x2c]));
                a = shiftLeft(a, 2);
                const int32_t y0 = limit(a);
                int32_t y1 = r[0x2d];
                if(atHigh(r[9]) >= atHigh(0x400000))
                {
                    int32_t x0 = limit(atHigh(r[9]) - atHigh(0x400000));
                    x0 = limit(mpy(x0, x0));
                    a = atHigh(wordMax) - mpy(x0, x0);
                    x0 = limit(a);
                    y1 = limit(mpy(x0, y1));
                    r[0x2d] = y1;
                }
                {
                    const int32_t x0 = limit(shiftLeft(mpy(r[9], r[9]), 2));
                    y1 = limit(mpy(x0, y1));
                }
                for(uint32_t k = 0; k < 32; ++k)
                    s.x[0x80 + k] = limit(wrap56(mpy(y0, s.y[0x80 + k]) + mpy(y1, s.y[0xc0 + k])));
            }
            {
                Acc a = atHigh(r[0x29]);
                const int32_t c = 0x400000;
                int32_t x0 = s.x[0x80];
                for(uint32_t k = 0; k < 32; ++k)
                {
                    const int32_t y1 = limit(a);
                    s.x[0x80 + k] = y1;
                    a = wrap56(a + mpy(x0, c));
                    a = wrap56(a - mpy(y1, c));
                    x0 = k + 1 < 32 ? s.x[0x80 + k + 1] : 0;
                }
                r[0x29] = limit(a);
            }

            // The carrier at the base frequency, phase-modulated by the sum.
            {
                Acc a = baseFrequency;
                Acc b = fmop::recPair(r, 0x1a);
                fmop::putPair(r, 0x1a, a);
                a = shiftRight(wrap56(a - b), 5);
                const int32_t y1 = high(a), y0 = low(a);
                a = b;
                b = fmop::recPair(r, 0x18);
                for(uint32_t k = 0; k < 32; ++k)
                {
                    a = wrap56(a + pair(y1, y0));
                    const Long l = limitLong(b);
                    s.x[0x20 + k] = l.high;
                    s.y[0x20 + k] = l.low;
                    b = wrap56(b + a);
                    const int32_t x1 = high(a), x0 = low(a);
                    a = shiftRight(atHigh(s.x[0x80 + k]), 12);
                    b = wrap56(b + a);
                    b = andHigh(b, 0x1fff);
                    b = wrap56(b + atHigh(int32_t(fmop::sineBase)));
                    a = pair(x1, x0);
                }
                fmop::putPair(r, 0x18, b);
            }
            for(uint32_t k = 0; k < 32; ++k) s.x[0xe0 + k] = fmop::interpolate(t, s, 0x20 + k, 2);
            fmop::reconstruct(r, s, 0x21);
            fmop::decimate(s, out);
        }
    };
}
