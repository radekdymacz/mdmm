#pragma once

#include "fnaMmFm.h"

namespace fna::mm
{
    namespace fmop
    {
        // The feed-forward comb of an operator chain: above half scale a term proportional to the previous sample is added.
        inline void feedForward(Scratch& s, const uint32_t base, const int32_t knobWord, int32_t& previous)
        {
            const Acc b = atHigh(knobWord);
            const int32_t y1 = b < atHigh(0x400000) ? 0 : limit(b - atHigh(0x400000));
            int32_t x0 = previous;
            for(uint32_t k = 0; k < 32; ++k)
            {
                const int32_t x1 = s.y[base + k];
                Acc a = shiftLeft(mpy(x0, y1), 4);
                a = wrap56(a + atHigh(x1));
                s.y[base + k] = limit(a);
                x0 = x1;
            }
            previous = x0;
        }

        // The decaying amplitude of an operator: above half scale the stored level shrinks by (1 - 2 e^2) per block (e = excess over
        // half scale); the level times 4 knob^2 is the amplitude used by the mixer.
        inline int32_t decayAmplitude(const int32_t knobWord, int32_t& levelState)
        {
            int32_t level = levelState;
            const Acc b = atHigh(knobWord);
            if(b >= atHigh(0x400000))
            {
                int32_t x0 = limit(b - atHigh(0x400000));
                x0 = limit(mpy(x0, x0));
                const Acc a = atHigh(wordMax) - mpy(x0, x0);
                x0 = limit(a);
                level = limit(mpy(level, x0));
                levelState = level;
            }
            const int32_t amplitude = limit(shiftLeft(mpy(knobWord, knobWord), 2));
            return limit(mpy(level, amplitude));
        }

        // One FM+-PAR operator chain (A, B and C use the same code with different record words and buffers):
        // ratio * base frequency -> phase ramp -> sine -> first difference -> tone pole -> feed-forward comb.
        struct ParOperator
        {
            int ratioKnob, frequencyRecord, phaseRecord, differenceState, toneState, combKnob, combState;
            uint32_t storeBase, buffer;
        };
        inline void parOperator(const FmTables& t, YRecord& r, Scratch& s, const Acc baseFrequency, const ParOperator& o)
        {
            const int32_t ratio = ratioOf(t, r[o.ratioKnob]);
            const Acc target = shiftLeft(mul48(ratio, high(baseFrequency), low(baseFrequency)), 3);
            const Acc old = recPair(r, o.frequencyRecord);
            putPair(r, o.frequencyRecord, target);
            const Acc step = shiftRight(wrap56(target - old), 5);
            Acc frequency = old;
            Acc phase = recPair(r, o.phaseRecord);
            phaseRamp(s, o.storeBase, frequency, pair(high(step), low(step)), phase);
            putPair(r, o.phaseRecord, phase);
            for(uint32_t k = 0; k < 32; ++k) s.y[o.buffer + k] = interpolate(t, s, o.storeBase + k, 0);
            // first difference into X $80, then the tone pole back into the operator buffer
            int32_t x0 = r[o.differenceState];
            for(uint32_t k = 0; k < 32; ++k)
            {
                const int32_t word = s.y[o.buffer + k];
                s.x[0x80 + k] = limit(atHigh(word) - atHigh(x0));
                x0 = word;
            }
            r[o.differenceState] = x0;
            tonePole(&s.x[0x80], &s.y[o.buffer], r[o.toneState], toneOf(t, r[0xa]));
            feedForward(s, o.buffer, r[o.combKnob], r[o.combState]);
        }
    }

    // FM+-PAR (descriptor 9, ABI id 76). Knobs: 1FRQ 1ENV 2FRQ 2ENV 3FRQ 3ENV TONE TUNE (words r6+4..r6+0x0b).
    // Three parallel operators A, B, C; A and B are mixed by their amplitudes, C is added, the sum phase-modulates the carrier.
    class FmPar : public FmVoice<FmPar>
    {
    public:
        // init: zero y11..y30; the four phase accumulators start at the sine base.
        void init()
        {
            YRecord& r = m_record;
            for(int o = 0x11; o <= 0x30; ++o) r[o] = 0;
            for(const int o : {0x10, 0x14, 0x18, 0x1c}) r[o] = int32_t(fmop::sineBase);
        }
        // trigger: the three operator amplitude levels are restored to full scale.
        void trigger() { m_record[0x32] = wordMax; m_record[0x33] = wordMax; m_record[0x34] = wordMax; }

        void render(const FmTables& t, const Pitch pitch, WordBlock& out)
        {
            YRecord& r = m_record;
            Scratch& s = m_scratch;
            const Long base = limitLong(mul48(0xbe37c, pitch.high, pitch.low));
            const Acc baseFrequency = pair(base.high, base.low);

            //                              ratio freq  phase diff  tone  comb comb  store   buffer
            fmop::parOperator(t, r, s, baseFrequency, {4,    0x12, 0x10, 0x20, 0x2c, 5,   0x2f, 0x20u, 0x80u});
            fmop::parOperator(t, r, s, baseFrequency, {6,    0x16, 0x14, 0x21, 0x2d, 7,   0x30, 0x40u, 0xc0u});
            fmop::parOperator(t, r, s, baseFrequency, {8,    0x1a, 0x18, 0x22, 0x2e, 9,   0x31, 0x20u, 0xe0u});

            // A and B weighted by their amplitudes into X $80, then C added.
            {
                const int32_t y1 = fmop::decayAmplitude(r[7], r[0x33]);
                const int32_t y0 = fmop::decayAmplitude(r[5], r[0x32]);
                for(uint32_t k = 0; k < 32; ++k)
                    s.x[0x80 + k] = limit(wrap56(mpy(y0, s.y[0x80 + k]) + mpy(y1, s.y[0xc0 + k])));
            }
            {
                const int32_t y0 = fmop::decayAmplitude(r[9], r[0x34]);
                for(uint32_t k = 0; k < 32; ++k)
                    s.x[0x80 + k] = limit(wrap56(atHigh(s.x[0x80 + k]) + mpy(s.y[0xe0 + k], y0)));
            }
            {
                Acc a = atHigh(r[0x2b]);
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
                r[0x2b] = limit(a);
            }

            // The carrier at the base frequency, phase-modulated by the sum.
            {
                Acc a = baseFrequency;
                Acc b = fmop::recPair(r, 0x1e);
                fmop::putPair(r, 0x1e, a);
                a = shiftRight(wrap56(a - b), 5);
                const int32_t y1 = high(a), y0 = low(a);
                a = b;
                b = fmop::recPair(r, 0x1c);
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
                fmop::putPair(r, 0x1c, b);
            }
            for(uint32_t k = 0; k < 32; ++k) s.x[0xe0 + k] = fmop::interpolate(t, s, 0x20 + k, 2);
            fmop::reconstruct(r, s, 0x23);
            fmop::decimate(s, out);
        }
    };
}
