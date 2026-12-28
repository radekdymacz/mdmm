#pragma once
// Monomachine FM+-STAT, FM+-PAR and FM+-DYN in float (the product path since 2026-10-31, owner decision "as long as it sounds the same"; the integer
// transliterations fnaMmFmStat.h / fnaMmFmPar.h / fnaMmFmDyn.h stay as the test oracle, docs/MACHINES.md "FM+ machines (Monomachine) DSP review").
//
// What the machines are, in DSP terms (read from the transliteration's instruction order): all three run at twice the output rate (32 samples a block)
// and end in the same stage.
//  * An operator is a 37-bit phase accumulator (13 bits of table index, 24 bits of fraction) whose increment glides linearly over the block from the
//    last block's to this block's frequency, a linearly interpolated 8192-entry sine, a first difference (a +6 dB/oct tilt), a one-pole low-pass
//    (the TONE coefficient; 0.5 fixed in FM+-DYN) and, above half knob, a feed-forward term (16 x excess x the previous sample) clipped at full scale.
//  * The feedback operator (STAT operator 1, DYN operator 2) adds its last output times the FB amount to the phase, reads the sine without
//    interpolation and does not keep the feedback in the phase: an exact integer loop here (serial by nature, a table read and a multiply a sample).
//  * The operators are weighted by control-rate amplitudes (squared knobs, decay levels), clipped, low-passed once more, and frequency-modulate the
//    carrier (the sum, as a word shifted left 12, is added to the carrier's phase every sample); the carrier sine is read at a quarter of full scale.
//  * The end stage is a polyphase half-band low-pass: two cascaded first-order all-pass sections in z^-2 per phase (coefficients 0x2bc9ca / 0x0cfce3,
//    then 0x6f0f12 / 0x4e63df), the even and odd outputs summed and halved twice; every output frame is written to both channels.
// Phases, increments, the ratio / tone / decay tables and every control-rate level stay the original's integer arithmetic (pitch exact, envelopes
// exact); the sine, the filters and the mix are float. The carrier's phase sees the float sum rounded down to a word, as the original does.
#include "fnaMmDecimatorFloat.h"
#include "fnaMmFmDyn.h"
#include "fnaMmFmPar.h"
#include "fnaMmFmStat.h"
#include "fnaMmRecord.h"
#include <cmath>
#include <cstdint>

namespace fna::mm
{
    namespace fmf
    {
        constexpr float kWord = 1.0f / 8388608.0f;
        constexpr float kFrac = 1.0f / 16777216.0f;
        constexpr float kMax = 8388607.0f / 8388608.0f;
        constexpr uint64_t kPhaseMask = (uint64_t(1) << 37) - 1;   // 13 index bits + 24 fraction bits
        constexpr int64_t kBase = int64_t(fmop::sineBase) << 24;    // the phase records keep the sine's address offset in their high word
        constexpr size_t N = 32;                                    // samples a block (twice the output rate)

        inline float clampWord(const float v) { return v < -1.0f ? -1.0f : (v > kMax ? kMax : v); }
        inline float flush(const float v) { return (v > -1.0e-20f && v < 1.0e-20f) ? 0.0f : v; }   // tiny-tail flush (WebAssembly has no flush-to-zero)

        inline Acc recPair(const Record& r, const int o) { return pair(r.y(o), r.y(o + 1)); }
        inline void putPair(Record& r, const int o, const Acc a) { r.y(o) = high(a); r.y(o + 1) = low(a); }

        // The FM+ init / trigger run on the integer machine (once a note): the record's Y words in and out.
        template<class M> void withMachine(Record& r, void (M::*fn)())
        {
            M m;
            for(int o = YRecord::first; o <= YRecord::last; ++o) m.record()[o] = r.y(o);
            (m.*fn)();
            for(int o = YRecord::first; o <= YRecord::last; ++o) r.y(o) = m.record()[o];
        }

        // The block's frequency glide of an operator: the target is stored, the step is (target - old) / 32 as a 48-bit pair.
        struct Glide { int64_t old, step; };
        inline Glide glide(Record& r, const int frequencyRecord, const Acc target)
        {
            const Acc old = recPair(r, frequencyRecord);
            putPair(r, frequencyRecord, target);
            const Acc step = shiftRight(wrap56(target - old), 5);
            return {old, pair(high(step), low(step))};
        }

        // An interpolated operator: 32 sines from the phase record (advanced by the glide), times `scale`. The phase of sample k is the closed form
        // u0 + k f0 + s k (k + 1) / 2 (the original's per-sample accumulation, exact modulo 2^37: no serial dependency).
        inline void sineRamp(const float* __restrict table, Record& r, const int phaseRecord, const Glide g, float* __restrict out, const float scale)
        {
            const uint64_t u0 = uint64_t(recPair(r, phaseRecord) - kBase);
            const uint64_t f0 = uint64_t(g.old), s = uint64_t(g.step);
            for(size_t k = 0; k < N; ++k)
            {
                const uint64_t u = (u0 + uint64_t(k) * f0 + s * uint64_t(k * (k + 1) / 2)) & kPhaseMask;
                const float* const e = table + 2 * (u >> 24);
                out[k] = (e[0] + e[1] * float(u & 0xffffff) * kFrac) * scale;
            }
            const uint64_t u = (u0 + uint64_t(N) * f0 + s * uint64_t(N * (N + 1) / 2)) & kPhaseMask;
            putPair(r, phaseRecord, Acc(u) + kBase);
        }

        // The feedback operator (exact integer loop): the phase advances by the frequency plus the last output times the FB gain, the sine is read at
        // the integer address, the feedback term is taken back out of the phase.
        inline void feedbackOperator(const FmTables& t, Record& r, const int phaseRecord, const int feedbackRecord, const Acc frequency, const int32_t gain,
                                     float* __restrict out)
        {
            int64_t v = recPair(r, phaseRecord) - kBase;
            int64_t a = recPair(r, feedbackRecord);
            const int32_t* const sine = t.sine;
            for(size_t k = 0; k < N; ++k)
            {
                const int64_t m = int64_t(uint64_t(v + frequency + a) & kPhaseMask);
                v = m - a;
                const int32_t w = sine[m >> 24];
                a = 2 * int64_t(w) * int64_t(gain);
                out[k] = float(w) * kWord;
            }
            putPair(r, phaseRecord, v + kBase);
            putPair(r, feedbackRecord, a);
        }

        // First difference (clipped), the one-pole low-pass with its output one sample behind, and the feed-forward term above half knob.
        inline void differentiate(float* __restrict x, float& previous)
        {
            float p = previous;
            for(size_t k = 0; k < N; ++k) { const float w = x[k]; x[k] = clampWord(w - p); p = w; }
            previous = p;
        }
        inline void tonePole(float* __restrict x, float& state, const float c)
        {
            FNA_MM_FLOAT_FAST
            float s = state;
            for(size_t k = 0; k < N; ++k) { const float in = x[k]; x[k] = s; s += c * (in - s); }
            // the original keeps only the state's word between blocks (its fraction is dropped, rounding down): about half an LSB less a block, which
            // through a slow pole (a low TONE) is a steady offset of a few LSB that the carrier integrates as a tiny frequency offset; kept (one floor a
            // block), so the float voice stays on the oracle's phase. It also ends a decaying tail exactly (no subnormals).
            state = std::floor(s * 8388608.0f) * kWord;
        }
        // `knobWord` above half scale: y = clip(x + 16 (knob - 1/2) x[n-1])
        inline float feedForwardAmount(const int32_t excessWord) { return 16.0f * float(excessWord) * kWord; }
        inline void feedForward(float* __restrict x, float& previous, const float amount)
        {
            float p = previous;
            if(amount == 0.0f) { previous = x[N - 1]; return; }
            for(size_t k = 0; k < N; ++k) { const float w = x[k]; x[k] = clampWord(w + amount * p); p = w; }
            previous = p;
        }
        inline int32_t excess(const int32_t knobWord) { const Acc b = atHigh(knobWord); return b < atHigh(0x400000) ? 0 : limit(b - atHigh(0x400000)); }

        // The carrier: the base frequency glides over the block; the sum (a word, rounded down as the original's limiter) shifted left 12 is added to
        // the phase every sample; the sine is read at a quarter of full scale.
        inline void carrier(const float* __restrict table, Record& r, const int frequencyRecord, const int phaseRecord, const Acc baseFrequency,
                            const float* __restrict sum, float* __restrict out)
        {
            const Acc old = recPair(r, frequencyRecord);
            putPair(r, frequencyRecord, baseFrequency);
            const Acc st = shiftRight(wrap56(baseFrequency - old), 5);
            const int64_t step = pair(high(st), low(st));
            int64_t f = old;
            uint64_t u = uint64_t(recPair(r, phaseRecord) - kBase);
            uint64_t addr[N];
            for(size_t k = 0; k < N; ++k)
            {
                f += step;
                addr[k] = u;
                const int64_t pm = int64_t(std::floor(sum[k] * 8388608.0f)) * 4096;
                u = (u + uint64_t(f) + uint64_t(pm)) & kPhaseMask;
            }
            putPair(r, phaseRecord, Acc(u) + kBase);
            for(size_t k = 0; k < N; ++k)
            {
                const float* const e = table + 2 * (addr[k] >> 24);
                out[k] = (e[0] + e[1] * float(addr[k] & 0xffffff) * kFrac) * 0.25f;
            }
        }

        // The polyphase half-band end stage. `st`: section 1 inputs (even, odd), section 2 inputs, section 1 outputs, section 2 outputs (the record's
        // eight words in the original's order). 32 samples in, 16 frames out, each written to both channels.
        inline void reconstruct(const float* __restrict in, float* __restrict st, int32_t* __restrict out)
        {
            FNA_MM_FLOAT_FAST
            constexpr float c0 = float(0x2bc9ca) * kWord, c1 = float(0x0cfce3) * kWord, d0 = float(0x6f0f12) * kWord, d1 = float(0x4e63df) * kWord;
            float s1xe = st[0], s1xo = st[1], s2xe = st[2], s2xo = st[3], s1ye = st[4], s1yo = st[5], s2ye = st[6], s2yo = st[7];
            for(size_t j = 0; j < N / 2; ++j)
            {
                const float e = in[2 * j], o = in[2 * j + 1];
                const float ye = s1xe + c0 * (e - s1ye), yo = s1xo + c1 * (o - s1yo);
                s1xe = e; s1xo = o; s1ye = ye; s1yo = yo;
                const float ze = s2xe + d0 * (ye - s2ye), zo = s2xo + d1 * (yo - s2yo);
                s2xe = ye; s2xo = yo; s2ye = ze; s2yo = zo;
                const int32_t w = floatToWord((ze + zo) * 0.25f);
                out[2 * j] = w; out[2 * j + 1] = w;
            }
            st[0] = flush(s1xe); st[1] = flush(s1xo); st[2] = flush(s2xe); st[3] = flush(s2xo);
            st[4] = flush(s1ye); st[5] = flush(s1yo); st[6] = flush(s2ye); st[7] = flush(s2yo);
        }

        inline Acc baseFrequency(const int64_t inc)
        {
            const Long base = limitLong(mul48(0xbe37c, hiWord(inc), int32_t(loWord(inc))));
            return pair(base.high, base.low);
        }
        inline Acc ratioFrequency(const FmTables& t, const int32_t knobWord, const Acc base)
        {
            return shiftLeft(mul48(fmop::ratioOf(t, knobWord), high(base), low(base)), 3);
        }
        inline float tone(const FmTables& t, const int32_t knobWord) { return float(fmop::toneOf(t, knobWord)) * kWord; }
        // A decaying operator level (above half knob it shrinks by 1 - 2 e^2 a block); returns level x 4 knob^2 (the integer control path).
        inline float amplitude(const int32_t knobWord, int32_t& level) { return float(fmop::decayAmplitude(knobWord, level)) * kWord; }
        inline void mix(float* __restrict sum, const float* __restrict a, const float ga, const float* __restrict b, const float gb)
        {
            FNA_MM_FLOAT_FAST
            for(size_t k = 0; k < N; ++k) sum[k] = clampWord(ga * a[k] + gb * b[k]);
        }
    }

    // FM+-PAR (descriptor 9): three parallel interpolated operators A, B, C (ratio, difference, TONE pole, feed-forward), A and B weighted by their
    // decaying amplitudes, C added, the sum low-passed and modulating the carrier.
    struct FmParFloat
    {
        static constexpr float kOutputLevel = 1.0f;   // the machine's output level relative to the original's word scale
        // fs: per operator (difference, tone, feed-forward) x 3 = 0..8, the sum's tone 9, the end stage 10..17
        static void init(Record& r) { fmf::withMachine<FmPar>(r, &FmPar::init); for(size_t i = 0; i < 18; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record& r) { fmf::withMachine<FmPar>(r, &FmPar::trigger); }
        static void render(Record& r, const int64_t inc, const FmTables& t, int32_t* const out)
        {
            using namespace fmf;
            const Acc base = baseFrequency(inc);
            const float c = tone(t, r.y(0xa));
            alignas(16) float op[3][N];
            struct O { int ratio, freq, phase, comb; };
            static constexpr O ops[3] = {{4, 0x12, 0x10, 5}, {6, 0x16, 0x14, 7}, {8, 0x1a, 0x18, 9}};
            for(size_t i = 0; i < 3; ++i)
            {
                float* const st = &r.fs[3 * i];
                sineRamp(t.sineF, r, ops[i].phase, glide(r, ops[i].freq, ratioFrequency(t, r.y(ops[i].ratio), base)), op[i], 1.0f);
                differentiate(op[i], st[0]);
                tonePole(op[i], st[1], c);
                feedForward(op[i], st[2], feedForwardAmount(excess(r.y(ops[i].comb))));
            }
            const float gb = amplitude(r.y(7), r.y(0x33));
            const float ga = amplitude(r.y(5), r.y(0x32));
            const float gc = amplitude(r.y(9), r.y(0x34));
            alignas(16) float sum[N];
            mix(sum, op[0], ga, op[1], gb);
            for(size_t k = 0; k < N; ++k) sum[k] = clampWord(sum[k] + op[2][k] * gc);
            tonePole(sum, r.fs[9], c);
            alignas(16) float carrierOut[N];
            carrier(t.sineF, r, 0x1e, 0x1c, base, sum, carrierOut);
            if constexpr(kOutputLevel != 1.0f) for(float& v : carrierOut) v *= kOutputLevel;
            reconstruct(carrierOut, &r.fs[10], out);
        }
    };

    // FM+-STAT (descriptor 8): operator 2 interpolated (ratio, difference, TONE, 2VOL feed-forward), operator 1 the feedback operator (ratio and fine
    // tune, 1FB), mixed by 2VOL^2 and the decaying 1ENV level, low-passed, modulating the carrier.
    struct FmStatFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: operator 2 (difference, tone, feed-forward) 0..2, operator 1 (difference, tone) 3..4, the sum's tone 5, the end stage 6..13
        static void init(Record& r) { fmf::withMachine<FmStat>(r, &FmStat::init); for(size_t i = 0; i < 14; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record& r) { fmf::withMachine<FmStat>(r, &FmStat::trigger); }
        static void render(Record& r, const int64_t inc, const FmTables& t, int32_t* const out)
        {
            using namespace fmf;
            const Acc base = baseFrequency(inc);
            const float c = tone(t, r.y(0xa));
            alignas(16) float op2[N], op1[N];
            sineRamp(t.sineF, r, 0x10, glide(r, 0x12, ratioFrequency(t, r.y(8), base)), op2, 1.0f);
            differentiate(op2, r.fs[0]);
            tonePole(op2, r.fs[1], c);
            feedForward(op2, r.fs[2], feedForwardAmount(excess(r.y(9))));
            {
                // operator 1's frequency: ratio x (1/2 + (1FIN - 1/2) / 4) x 2, constant over the block (the integer control path)
                int32_t x0 = fmop::ratioOf(t, r.y(4));
                Acc b = atHigh(r.y(5)) - atHigh(0x400000);
                b = shiftRight(b, 2);
                b = wrap56(b + atHigh(0x400000));
                const int32_t x1 = limit(b);
                x0 = limit(shiftLeft(mpy(x1, x0), 1));
                const Acc f = shiftLeft(mul48(x0, high(base), low(base)), 3);
                feedbackOperator(t, r, 0x14, 0x1c, pair(high(f), low(f)), limit(shiftRight(atHigh(r.y(7)), 11)), op1);
            }
            differentiate(op1, r.fs[3]);
            tonePole(op1, r.fs[4], c);
            // the weights: 4 x 2VOL^2 for operator 2; operator 1 by 4 x 1ENV^2 times its decay level (above half knob it shrinks by 1 - 2 e^2 a block)
            const int32_t g2 = limit(shiftLeft(mpy(r.y(9), r.y(9)), 2));
            int32_t y1 = r.y(0x2a);
            if(atHigh(r.y(6)) >= atHigh(0x400000))
            {
                int32_t e = limit(atHigh(r.y(6)) - atHigh(0x400000));
                e = limit(mpy(e, e));
                e = limit(wrap56(atHigh(wordMax) - mpy(e, e)));
                y1 = limit(mpy(e, y1));
                r.y(0x2a) = y1;
            }
            y1 = limit(mpy(limit(shiftLeft(mpy(r.y(6), r.y(6)), 2)), y1));
            alignas(16) float sum[N];
            mix(sum, op2, float(g2) * kWord, op1, float(y1) * kWord);
            tonePole(sum, r.fs[5], c);
            alignas(16) float carrierOut[N];
            carrier(t.sineF, r, 0x18, 0x16, base, sum, carrierOut);
            if constexpr(kOutputLevel != 1.0f) for(float& v : carrierOut) v *= kOutputLevel;
            reconstruct(carrierOut, &r.fs[6], out);
        }
    };

    // FM+-DYN (descriptor 10): operator 1 interpolated with a decaying pitch envelope (1FEN) and a decaying feed-forward (1VEN, 1VOL), operator 2 the
    // feedback operator at 4 x 2FRQ^2 times the base (2FB), TONE fixed at 0.5; mixed by 1VOL and the decaying 2ENV level, modulating the carrier.
    struct FmDynFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: operator 1 (difference, tone, feed-forward) 0..2, operator 2 (difference, tone) 3..4, the sum's tone 5, the end stage 6..13
        static void init(Record& r) { fmf::withMachine<FmDyn>(r, &FmDyn::init); for(size_t i = 0; i < 14; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record& r) { fmf::withMachine<FmDyn>(r, &FmDyn::trigger); }
        static void render(Record& r, const int64_t inc, const FmTables& t, int32_t* const out)
        {
            using namespace fmf;
            const Acc base = baseFrequency(inc);
            alignas(16) float op1[N], op2[N];
            {
                // operator 1: the base frequency plus the decaying pitch envelope, times the 1FRQ word (the integer control path)
                Acc b = mpy(-int64_t(t.decay[uint32_t(FmDyn::envelopeIndex(r.y(5)))]), r.y(0x2e));
                r.y(0x2e) = limit(b);
                b = shiftRight(b, 12);
                const Acc a = wrap56(base + b);
                const int32_t x0 = limit(atHigh(r.y(4)) > atHigh(0x7effff) ? atHigh(wordMax) : atHigh(r.y(4)));
                sineRamp(t.sineF, r, 0x10, glide(r, 0x12, shiftLeft(mul48(x0, high(a), low(a)), 1)), op1, 1.0f);
            }
            differentiate(op1, r.fs[0]);
            tonePole(op1, r.fs[1], 0.5f);
            {
                // the 1VEN level decays by the table; 1VOL plus the level above half scale sets the feed-forward amount
                const Acc a = mpy(-int64_t(t.decay[uint32_t(FmDyn::envelopeIndex(r.y(7)))]), r.y(0x2c));
                r.y(0x2c) = limit(a);
                Acc b = wrap56(atHigh(r.y(6)) + a);
                b = wrap56(b - atHigh(0x400000));
                feedForward(op1, r.fs[2], feedForwardAmount(b < 0 ? 0 : limit(b)));
            }
            {
                // operator 2: frequency = 4 x 2FRQ^2 x base, the feedback operator with 2FB
                const int32_t x0 = limit(atHigh(r.y(8)) > atHigh(0x7effff) ? atHigh(wordMax) : atHigh(r.y(8)));
                const int32_t squared = limit(mpy(x0, x0));
                const Acc f = shiftLeft(mul48(squared, high(base), low(base)), 2);
                feedbackOperator(t, r, 0x14, 0x1e, pair(high(f), low(f)), limit(shiftRight(atHigh(r.y(0xa)), 11)), op2);
            }
            differentiate(op2, r.fs[3]);
            tonePole(op2, r.fs[4], 0.5f);
            const int32_t g1 = limit(shiftLeft(wrap56(mpy(r.y(6), r.y(6)) + atHigh(r.y(0x2c))), 2));
            int32_t y1 = r.y(0x2d);
            if(atHigh(r.y(9)) >= atHigh(0x400000))
            {
                int32_t e = limit(atHigh(r.y(9)) - atHigh(0x400000));
                e = limit(mpy(e, e));
                e = limit(atHigh(wordMax) - mpy(e, e));
                y1 = limit(mpy(e, y1));
                r.y(0x2d) = y1;
            }
            y1 = limit(mpy(limit(shiftLeft(mpy(r.y(9), r.y(9)), 2)), y1));
            alignas(16) float sum[N];
            mix(sum, op1, float(g1) * kWord, op2, float(y1) * kWord);
            tonePole(sum, r.fs[5], 0.5f);
            alignas(16) float carrierOut[N];
            carrier(t.sineF, r, 0x1a, 0x18, base, sum, carrierOut);
            if constexpr(kOutputLevel != 1.0f) for(float& v : carrierOut) v *= kOutputLevel;
            reconstruct(carrierOut, &r.fs[6], out);
        }
    };
}
