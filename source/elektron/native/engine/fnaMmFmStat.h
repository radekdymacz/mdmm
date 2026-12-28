#pragma once

#include "fnaMmFm.h"

namespace fna::mm
{
    // FM+-STAT (descriptor 8, ABI id 75). Knobs: 1FRQ 1FIN 1ENV 1FB 2FRQ 2VOL TONE TUNE (words r6+4..r6+0x0b).
    class FmStat : public FmVoice<FmStat>
    {
    public:
        // init: zero y11..y28; the three phase accumulators start at the sine base.
        void init()
        {
            YRecord& r = m_record;
            for(int o = 0x11; o <= 0x28; ++o) r[o] = 0;
            r[0x10] = int32_t(fmop::sineBase);
            r[0x14] = int32_t(fmop::sineBase);
            r[0x16] = int32_t(fmop::sineBase);
        }
        // trigger: the 1ENV decay level is restored to full scale.
        void trigger() { m_record[0x2a] = wordMax; }

        // The render. Scratch map (the original's low X/Y words): Y $80/$c0 operator buffers, X $80 sum buffer,
        // X:Y $20.. phase address/fraction pairs, X $de..$ff and Y $1e.. the two reconstruction filters' streams.
        void render(const FmTables& t, const Pitch pitch, WordBlock& out)
        {
            YRecord& r = m_record;
            Scratch& s = m_scratch;

            // Pitch times 0x0be37c (a 48-bit by 24-bit multiply), kept as the base frequency of all three operators.
            const Long base = limitLong(mul48(0xbe37c, pitch.high, pitch.low));
            const Acc baseFrequency = pair(base.high, base.low);

            // Operator 2 (the "2FRQ" operator): frequency ratio table, frequency interpolated over the block.
            {
                const int32_t ratio = fmop::ratioOf(t, r[8]);
                const Acc target = shiftLeft(mul48(ratio, high(baseFrequency), low(baseFrequency)), 3);
                const Acc old = fmop::recPair(r, 0x12);
                fmop::putPair(r, 0x12, target);
                const Acc step = shiftRight(wrap56(target - old), 5);
                Acc frequency = old;
                Acc phase = fmop::recPair(r, 0x10);
                fmop::phaseRamp(s, 0x20, frequency, pair(high(step), low(step)), phase);
                fmop::putPair(r, 0x10, phase);
            }
            for(uint32_t k = 0; k < 32; ++k) s.y[0x80 + k] = fmop::interpolate(t, s, 0x20 + k, 0);
            fmop::differentiate(s, 0x80, r[0x1a]);
            fmop::tonePole(&s.y[0x80], &s.y[0x80], r[0x28], fmop::toneOf(t, r[0xa]));

            // 2VOL: above half scale a first-order feed-forward term (previous sample times the excess) is added.
            {
                const Acc b = atHigh(r[9]);
                const int32_t y1 = b < atHigh(0x400000) ? 0 : limit(b - atHigh(0x400000));
                int32_t x0 = r[0x1e];
                for(uint32_t k = 0; k < 32; ++k)
                {
                    const int32_t x1 = s.y[0x80 + k];
                    Acc a = shiftLeft(mpy(x0, y1), 4);
                    a = wrap56(a + atHigh(x1));
                    s.y[0x80 + k] = limit(a);
                    x0 = x1;
                }
                r[0x1e] = x0;
            }

            // Operator 1 (the "1FRQ" modulator with feedback): frequency from ratio and fine tune, constant over the block.
            {
                int32_t x0 = fmop::ratioOf(t, r[4]);
                Acc b = atHigh(r[5]) - atHigh(0x400000);
                b = shiftRight(b, 2);
                b = wrap56(b + atHigh(0x400000));
                const int32_t x1 = limit(b);
                b = shiftLeft(mpy(x1, x0), 1);
                x0 = limit(b);
                const Acc f = shiftLeft(mul48(x0, high(baseFrequency), low(baseFrequency)), 3);
                const Acc frequency = pair(high(f), low(f));
                b = fmop::recPair(r, 0x14);
                x0 = limit(shiftRight(atHigh(r[7]), 11));
                Acc a = fmop::recPair(r, 0x1c);
                for(uint32_t k = 0; k < 32; ++k)
                {
                    b = wrap56(b + frequency);
                    b = wrap56(b + a);
                    b = andHigh(b, 0x1fff);
                    b = wrap56(b + atHigh(int32_t(fmop::sineBase)));
                    const int32_t address = high(b);
                    b = wrap56(b - a);
                    const int32_t sine = fmop::sineAt(t, address);
                    a = mpy(sine, x0);
                    s.y[0xc0 + k] = sine;
                }
                fmop::putPair(r, 0x14, b);
                fmop::putPair(r, 0x1c, a);
            }
            fmop::differentiate(s, 0xc0, r[0x1b]);
            fmop::tonePole(&s.y[0xc0], &s.y[0xc0], r[0x29], fmop::toneOf(t, r[0xa]));

            // Mix of the two operators into the X sum buffer, with the 1ENV decay level applied to operator 1.
            {
                Acc a = shiftLeft(mpy(r[9], r[9]), 2);
                const int32_t y0 = limit(a);
                const Acc b0 = atHigh(r[6]);
                int32_t y1 = r[0x2a];
                if(b0 >= atHigh(0x400000))
                {
                    Acc b = b0 - atHigh(0x400000);
                    a = atHigh(wordMax);
                    int32_t x0 = limit(b);
                    b = mpy(x0, x0);
                    x0 = limit(b);
                    a = wrap56(a - mpy(x0, x0));
                    x0 = limit(a);
                    a = mpy(x0, y1);
                    y1 = limit(a);
                    r[0x2a] = y1;
                }
                {
                    int32_t x0 = r[6];
                    a = shiftLeft(mpy(x0, x0), 2);
                    x0 = limit(a);
                    a = mpy(x0, y1);
                    y1 = limit(a);
                }
                for(uint32_t k = 0; k < 32; ++k)
                    s.x[0x80 + k] = limit(wrap56(mpy(y0, s.y[0x80 + k]) + mpy(y1, s.y[0xc0 + k])));
            }
            {
                Acc a = atHigh(r[0x27]);
                const int32_t c = fmop::toneOf(t, r[0xa]);
                int32_t x0 = s.x[0x80];
                for(uint32_t k = 0; k < 32; ++k)
                {
                    const int32_t y1 = limit(a);
                    s.x[0x80 + k] = y1;
                    a = wrap56(a + mpy(x0, c));
                    a = wrap56(a - mpy(y1, c));
                    x0 = k + 1 < 32 ? s.x[0x80 + k + 1] : 0;
                }
                r[0x27] = limit(a);
            }

            // Operator 3 (the carrier, the base frequency itself): phase-modulated by the summed operators.
            {
                Acc a = baseFrequency;
                Acc b = fmop::recPair(r, 0x18);
                fmop::putPair(r, 0x18, a);
                a = shiftRight(wrap56(a - b), 5);
                const int32_t y1 = high(a), y0 = low(a);
                a = b;
                b = fmop::recPair(r, 0x16);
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
                fmop::putPair(r, 0x16, b);
            }
            for(uint32_t k = 0; k < 32; ++k) s.x[0xe0 + k] = fmop::interpolate(t, s, 0x20 + k, 2);

            fmop::reconstruct(r, s, 0x1f);
            fmop::decimate(s, out);
        }
    };
}
