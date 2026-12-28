#pragma once

#include "fnaMmSwaveCore.h"

// VO-6 (Monomachine machine 11, docs/MACHINES.md (VO-6 (Monomachine) machine DSP review)): a formant synthesiser. A band-limited step train (the glottal pulses, one step per
// period, the shared step machinery of the SWAVE family) is mixed with a Fibonacci noise (voicing against breath), run through a cascade of four
// resonators whose positions come from the VOC1 and VOC2 knobs, and mixed with a consonant: one of 21 phonemes chosen by CONS at the trigger, each
// a set of envelope times (setup, run once at the trigger) and a per-block frame routine that moves the formant positions toward the consonant's
// locus, filters the noise through the consonant's own biquad and fades the vowel. A second bank of four resonators shapes the noise; the vowel
// level is normalised by a table-driven gain of its smoothed energy; a fixed biquad ends the voice.
//
// The routine reads the CPU words y4 (VOC1) y5 (VOC2) y6 (V-SW) y7 (VOIC) y8 (CONS) y9 (CLEN) y10 (CVOL), the pitch word x(-0x27) and y(0xaf)
// (a CPU-written word that no DSP routine writes: it scales the consonant timing, see the review record); it owns the rest of the record.
#ifdef VO6_COVER
#include <array>
namespace fna::mm::vo { inline std::array<uint64_t, 128> cover{}; }
#define VO6_COV(n) (++::fna::mm::vo::cover[size_t(n)])
#else
#define VO6_COV(n) ((void)0)
#endif

namespace fna::mm::vo
{
    using swave::Scratch;
    using swave::geAcc;
    using swave::gtAcc;

    // Table addresses in the flat memory of the original (docs/MACHINES.md (VO-6 (Monomachine) machine DSP review) "Data dependency audit").
    constexpr uint32_t formantGainBase = 0x1001d1;      // Y: four 1568-word input-gain curves, one per formant, 0x620 apart
    constexpr uint32_t formantGainStride = 0x620;
    constexpr uint32_t formantCosineBase = 0x141b23;    // X (= Y): the resonator cosine curve, 1557 words from here (a window of the filter ROM block)

    struct Vo6Voice
    {
        // ------------------------------------------------------------------------------------------------------------------------------
        // Machine change. y0 is the stale register the dispatcher leaves (the original stores it in y(0x23)); the product passes 0.
        static void init(Record& r, const int32_t y0 = 0)
        {
            for(int i = 0; i < 0x30; ++i) r.x(swave::ringBase + i) = 0;
            r.x(0xc) = 0; r.y(0xc) = 0;
            r.y(0xd) = 0x88;
            r.x(0x1e) = 0xa; r.y(0x1e) = 1;
            for(int o = 0x14; o <= 0x1b; ++o) { r.x(o) = 0; r.y(o) = 0; }
            r.x(0x1c) = 0; r.y(0x1d) = 0; r.y(0x1c) = 0;
            r.y(0x23) = y0; r.y(0x25) = 0; r.y(0x33) = 0x64;
            Acc b = mac(fromWord(0x49f427), 0x19aa73, r.y(5));
            r.x(0x31) = 0x6277c6; r.x(0x32) = limit(b);
            r.y(0x31) = 0x6277c6; r.y(0x32) = 0x679171;
            for(size_t i = 0; i < kVoFloats; ++i) r.fs[i] = 0.0f;   // the float voice's ring, resonators and biquads
        }

        // ------------------------------------------------------------------------------------------------------------------------------
        // A note: restarts the envelopes and runs the setup of the phoneme chosen by CONS.
        template<class Rom>
        static void trigger(Record& r, const Rom& rom)
        {
            Acc a = asl(r.pair(0x10), 1);
            r.x(0x10) = limit(a); r.y(0x10) = wrap24(a0(a));
            r.x(0x1f) = 1; r.y(0x1f) = 0;
            r.x(0x23) = 2; r.y(0x25) = 0;
            r.x(0x27) = 3; r.y(0x27) = 0x7ffff8; r.y(0x28) = 1;
            r.y(0x36) = 1; r.x(0x37) = 0; r.y(0x37) = 0xf;
            r.x(0x36) = r.y(8);
            const int phoneme = phonemeIndex(r);
            // the consonant length knob to the fourth power times 0x562 (timing, in blocks, of the consonant's attack and tail)
            const int32_t square = limit(mpy(r.y(9), r.y(9)));
            const int32_t timing = limit(mpy(0x562, limit(mpy(square, square))));
            r.y(0x20) = 0;
            setup(r, rom, phoneme, timing);
        }

        // The phoneme (0..20) of the CONS word stored at the trigger: 21 x (word >> 23 as a fraction), as the original's table index.
        static int phonemeIndex(const Record& r)
        {
            const int32_t index = a1(mpy(r.x(0x36), 0x15));
            return index < 0 ? 0 : index > 20 ? 20 : index;
        }

        // ------------------------------------------------------------------------------------------------------------------------------
        // Float: the float voice (the product path, owner decision 2026-10-31 "as long as it sounds the same"): the same control path (formant
        // positions, phoneme frames, envelopes, coefficient and level ramps, the energy and its gain) on float audio (the step ring, the excitation, the
        // eight resonators, the two biquads); false: the integer transliteration (the oracle).
        template<bool Float = false, class Rom>
        static void render(Record& r, const Rom& rom, WordBlock& out)
        {
            if constexpr(Float) renderFloat(r, rom, swave::pitchIncrement(rom, r.x(-0x27)), out);
            else renderWith(r, rom, swave::pitchIncrement(rom, r.x(-0x27)), out);
        }

        // Float words of the record (the float voice): the step ring, the vowel and the noise resonators (y[n-1], y[n-2] each), the consonant noise's
        // biquad and the output biquad (x[n-1], x[n-2], y[n-1], y[n-2] each).
        static constexpr size_t kVoRing = 0, kVowelRes = 64, kNoiseRes = 72, kNoiseBq = 80, kOutBq = 84, kVoFloats = 88;
        static constexpr float kOutputLevel = 1.0f;   // the machine's output level relative to the original's word scale

        template<class Rom>
        static void renderWith(Record& r, const Rom& rom, const Acc increment, WordBlock& out)
        {
            Scratch s;
            for(int i = 0x44; i <= 0x4b; ++i) s.x[size_t(i)] = 0;
            s.y[0x10] = limit(increment);
            r.y(0x11) = limit(increment);
            formantBases(r, s);
            stepTrain(r, s, rom, increment);
            noiseAndExcitation(r, s);
            envelopes(r);
            frame(r, s, rom);
            formantBank(r, s, rom);
            outputStage(r, s, rom, out);
        }

    private:
        // ---- block start: the four formant positions -------------------------------------------------------------------------------
        static void formantBases(Record& r, Scratch& s)
        {
            Acc a = wrap56(mpy(0x1300a8, r.y(4)) + fromWord(0x3c0d29));
            Acc b = mac(fromWord(0x49f427), 0x19aa73, r.y(5));
            s.x[0x40] = limit(a);
            s.x[0x41] = limit(b);
            s.x[0x42] = 0x6277c6;
            s.x[0x43] = 0x679171;
            // the third formant keeps a gap above the second
            const Acc gap = wrap56(fromWord(s.x[0x42]) - fromWord(s.x[0x41]));
            if(!geAcc(gap, fromWord(0x1a52f))) s.x[0x42] = limit(wrap56(fromWord(s.x[0x41]) + fromWord(0x1a52f)));
            // while a consonant is waiting (state 0 and 1) the positions and the pitch of the last full block are held
            if(r.x(0x23) > 1)
            {
                r.x(0x31) = s.x[0x40]; r.x(0x32) = s.x[0x41]; r.y(0x31) = s.x[0x42]; r.y(0x32) = s.x[0x43];
                r.y(0x33) = s.y[0x10];
            }
            else
            {
                s.x[0x40] = r.x(0x31); s.x[0x41] = r.x(0x32); s.x[0x42] = r.y(0x31); s.x[0x43] = r.y(0x32);
                s.y[0x10] = r.y(0x33);
            }
        }

        // ---- glottal step train: period from the pitch increment, steps into the ring ------------------------------------------------
        template<class Rom, bool Float = false>
        static void stepTrain(Record& r, Scratch& s, const Rom& rom, const Acc)
        {
            Acc a = fromWord(s.y[0x10]);
            Acc b = fromWord(clb(a));
            a = normf(a1(b), a);
            const int32_t divisor = limit(a);
            if constexpr(Float) a = fromWord(swave::periodQuotient(divisor));
            else
            {
                a = fromWord(0x2b1100);
                bool carry = false;
                for(int i = 0; i < 24; ++i) a = swave::divStep(a, divisor, carry);
                a = fromWord(sext24(a0(a)));
            }
            b = wrap56(b + fromWord(0x1d));
            a = normf(a1(b), a);
            Acc time = swave::collectSteps(s, r.pair(0xc), fromPair(a1(a), a0(a)));
            r.putPairRaw(0xc, time);
            s.y[swave::ampCell] = 0xccccd; s.y[swave::ampCell + 1] = 0xccccd;
            r.y(0xf) = 0x100;
            const int oldWrite = r.y(0xd);
            int write = oldWrite + 0x10;
            if(write == 0x98) write -= 0x40;
            r.y(0xd) = write;
            for(int i = 0; i < 0x10; ++i) r.x(oldWrite + i) = 0;
            int amp = 0;
            if constexpr(Float) { swave::clearRingFloat(r, oldWrite); swave::accumulateStepsFloat(r, s, rom.floatTables(), write - swave::ringBase, amp); }
            else swave::accumulateSteps(r, s, rom, write - swave::ringBase, amp);
        }

        // ---- noise (Fibonacci sequence mod 2^24) and the voicing mix of the excitation, X:$0f..$1f ---------------------------------------
        static void noiseAndExcitation(Record& r, Scratch& s)
        {
            uint32_t bw = u24(r.x(0x1e)), xw = u24(r.y(0x1e));
            for(int k = 0; k < 8; ++k)
            {
                bw = (bw + xw) & 0xffffff;
                const uint32_t held = xw;
                xw = bw;
                s.x[size_t(0x30 + 2 * k)] = sext24(bw);
                const uint32_t aw = (held + xw) & 0xffffff;
                xw = aw;
                s.x[size_t(0x31 + 2 * k)] = sext24(aw);
            }
            r.x(0x1e) = sext24(xw); r.y(0x1e) = sext24(bw);

            // VOIC: the noise level is y7 / 512, the pulse level (y7 - 1) / 2
            Acc ya = fromWord(r.y(7));
            Acc yb = asr(ya, 9);
            ya = asr(wrap56(ya + fromWord(-0x800000)), 1);   // add #>$800000: a 24-bit immediate is sign extended
            const int32_t noiseLevel = limit(yb), pulseLevel = limit(ya);
            const int32_t decay = 0x100000;
            const int write = r.y(0xd);
            Acc b = fromWord(s.x[0x0f]);
            int r2 = 0x0f;
            for(int i = 0; i < 16; ++i)
            {
                const int32_t y0 = s.x[size_t(0x30 + i)];
                const Acc held = mpy(decay, y0);
                s.x[size_t(r2++)] = limit(b);
                b = mpy(y0, noiseLevel);
                b = mac(b, pulseLevel, r.x(write + i));
                s.x[size_t(0x30 + i)] = limit(held);
            }
            s.x[size_t(r2)] = limit(b);
        }

        // ---- the three envelope state machines ------------------------------------------------------------------------------------
        static void envelopes(Record& r)
        {
            // vowel level y23 (x23: 0 and 1 fading out and waiting, 2 waiting, 3 ramping up, 4 holding)
            {
                bool goOn = true;
                if(r.x(0x23) < 2)
                {
                    const Acc a = mpy(r.y(0x23), r.y(0xaf));
                    // fading out, or waiting for the setup's delay: the other two machines do not run in these blocks
                    VO6_COV(42);
                    if(gtAcc(a, fromWord(0x147ae))) { VO6_COV(43); r.y(0x23) = limit(wrap56(a - fromWord(0xedc6))); return; }
                    r.y(0x23) = 0;
                    if(r.y(0x25) > 0) { VO6_COV(44); r.y(0x25) = r.y(0x25) - 1; return; }
                    VO6_COV(45);
                    r.x(0x23) = 2;
                }
                if(goOn && r.x(0x23) == 2)
                {
                    if(r.x(0x24) > 0) { VO6_COV(46); r.x(0x24) = r.x(0x24) - 1; goOn = false; }
                    else { VO6_COV(47); r.x(0x23) = 3; }
                }
                if(goOn)
                {
                    if(r.y(0x23) > 0x7eb852) { VO6_COV(48); r.y(0x23) = 0x7fffac; r.x(0x23) = 4; }
                    else { VO6_COV(49); r.y(0x23) = limit(wrap56(fromWord(r.y(0x24)) + fromWord(r.y(0x23)))); }
                }
            }
            // consonant level y1f (x1f: 1 rising, 2 holding, 3 falling by steps, 4 falling to zero, 5 off)
            {
                bool goOn = true;
                if(r.x(0x1f) < 2)
                {
                    VO6_COV(61);
                    if(r.y(0x1f) > 0x7eb852) r.x(0x1f) = 2;
                    else { r.y(0x1f) = limit(wrap56(fromWord(r.x(0x20)) + fromWord(r.y(0x1f)))); goOn = false; }
                }
                if(goOn && r.x(0x1f) == 2)
                {
                    VO6_COV(62);
                    if(r.y(0x20) > 0) { r.y(0x20) = r.y(0x20) - 1; goOn = false; }
                    else r.x(0x1f) = 3;
                }
                if(goOn && r.x(0x1f) == 3)
                {
                    VO6_COV(63);
                    if(r.x(0x21) > 0) { r.y(0x1f) = limit(wrap56(fromWord(r.y(0x1f)) - fromWord(r.y(0x21)))); r.x(0x21) = r.x(0x21) - 1; goOn = false; }
                    else r.x(0x1f) = 4;
                }
                if(goOn)
                {
                    VO6_COV(64);
                    if(r.y(0x1f) < 0x147ae) { VO6_COV(65); r.y(0x1f) = 0; r.x(0x1f) = 5; }
                    else r.y(0x1f) = limit(wrap56(fromWord(r.y(0x1f)) - fromWord(r.x(0x22))));
                }
            }
            // voice switch level y27 (x27: 1 waiting, 2 fading, 3 off)
            {
                const int32_t state = r.x(0x27);
                bool fade = state == 2;
                if(state < 2)
                {
                    VO6_COV(66);
                    if(r.x(0x28) > 0) { VO6_COV(67); r.x(0x28) = r.x(0x28) - 1; return; }
                    r.x(0x27) = wrap24(int64_t(state) + 1);
                    fade = true;
                }
                if(fade)
                {
                    VO6_COV(68);
                    if(r.y(0x27) >= 0x147ae) r.y(0x27) = limit(wrap56(fromWord(r.y(0x27)) - fromWord(0x2526e)));
                    else { r.x(0x27) = wrap24(int64_t(r.x(0x27)) + 1); r.y(0x27) = 0; }
                }
            }
        }

        // ---- the biquad of the consonant noise and of the output (five coefficients in Y:$30..$34, state in the record) ----------------
        static void biquad(Record& r, Scratch& s, const int in, const int out, const int state)
        {
            int32_t x0 = r.x(state), y1 = r.x(state + 1), y0 = r.y(state), x1 = r.y(state + 1);
            s.x[size_t(in - 1)] = x0; s.x[size_t(in - 2)] = y1;
            int r1 = in, r2 = in - 1, r3 = in - 2, r5 = out, r4 = 0;
            const auto coefficient = [&]() { const int32_t v = s.y[size_t(0x30 + r4)]; r4 = (r4 + 1) % 5; return v; };
            x0 = s.x[size_t(r1++)]; y1 = coefficient();
            for(int i = 0; i < 16; ++i)
            {
                Acc a = mpy(x0, y1);          x0 = s.x[size_t(r2++)]; y1 = coefficient();
                a = mac(a, x0, y1);           x0 = s.x[size_t(r3++)]; y1 = coefficient();
                a = mac(a, x0, y1);           y1 = coefficient();
                a = mac(a, -y1, y0);          y1 = coefficient();
                a = mac(a, -y1, x1);          x0 = s.x[size_t(r1++)]; y1 = coefficient();
                a = asl(a, 1);                x1 = y0;
                s.x[size_t(r5++)] = limit(a); y0 = limit(a);
            }
            x0 = s.x[size_t(r2)]; y1 = s.x[size_t(--r2)];
            r.x(state) = x0; r.x(state + 1) = y1; r.y(state) = y0; r.y(state + 1) = x1;
        }

        static void copyNoise(Scratch& s) { for(int i = 0; i < 16; ++i) s.x[size_t(0x20 + i)] = s.x[size_t(0x30 + i)]; }
        static void coefficients(Scratch& s, const int32_t c0, const int32_t c1, const int32_t c2, const int32_t c3, const int32_t c4)
        {
            s.y[0x30] = c0; s.y[0x31] = c1; s.y[0x32] = c2; s.y[0x33] = c3; s.y[0x34] = c4;
        }
        // The formant offset towards a consonant's locus: (target - position) x consonant level.
        static int32_t toward(const int32_t target, const int32_t position, const int32_t level)
        {
            return limit(mpy(limit(wrap56(fromWord(target) - fromWord(position))), level));
        }
        // The vowel block X:$10.. plus the filtered copy at X:$20.. (consonant level y1f and a second gain x1), in place.
        static void crossfade(Record& r, Scratch& s, const int32_t x1)
        {
            const int32_t x0 = r.y(0x1f);
            for(int i = 0; i < 16; ++i)
            {
                Acc a = mpy(s.x[size_t(0x20 + i)], x0);
                a = mac(a, s.x[size_t(0x10 + i)], x1);
                s.x[size_t(0x10 + i)] = limit(a);
            }
        }
        static void duck(Record& r, const int32_t threshold, const int32_t state)
        {
            if(state > threshold) r.y(0x28) = 2;
        }

        // ---- the consonant frame: one routine per phoneme (Y:$101a66 in the original), run every block while the consonant is active -----
        // The phoneme's constants (locus targets t0..t2, gains g and h, the biquad coefficients c0..c4) come from its row of the frame table; what each
        // phoneme does with them (which formant offsets it moves, whether it filters the noise or the vowel, how it ducks the vowel) is code.
        // The integer audio of a consonant frame (the oracle): the scratch blocks X:$10 (vowel), $20 (filtered noise), $30 (noise).
        struct IntAudio
        {
            Record& r; Scratch& s;
            void copyNoise() { Vo6Voice::copyNoise(s); }
            void filterNoise(const int in, const int32_t c0, const int32_t c1, const int32_t c2, const int32_t c3, const int32_t c4)
            {
                coefficients(s, c0, c1, c2, c3, c4); biquad(r, s, in, 0x20, 0x1c);
            }
            void crossfade(const int32_t x1) { Vo6Voice::crossfade(r, s, x1); }
            void halfNoisePlusVowel()
            {
                for(int i = 0; i < 16; ++i)
                    s.x[size_t(0x30 + i)] = limit(wrap56(asr(fromWord(s.x[size_t(0x30 + i)]), 1) + fromWord(s.x[size_t(0x10 + i)])));
            }
            void copyNoiseScaleVowel(const int32_t gain)
            {
                for(int i = 0; i < 16; ++i)
                {
                    s.x[size_t(0x20 + i)] = s.x[size_t(0x30 + i)];
                    s.x[size_t(0x10 + i)] = limit(mpy(s.x[size_t(0x10 + i)], gain));
                }
            }
        };

        template<class Rom>
        static void frame(Record& r, Scratch& s, const Rom& rom) { IntAudio au{r, s}; frameWith(r, s, rom, au); }

        template<class Rom, class Audio>
        static void frameWith(Record& r, Scratch& s, const Rom& rom, Audio& au)
        {
            const int32_t env = r.y(0x1f);
            const auto o44 = [&](const int k, const int32_t v) { s.x[size_t(0x44 + k)] = v; };
            const auto base = [&](const int k) { return s.x[size_t(0x40 + k)]; };
            if(r.x(0x23) == 1 || r.y(0x28) > 1) { VO6_COV(60); au.copyNoise(); return; }
            const int p = phonemeIndex(r);
            VO6_COV(21 + p);
            const auto k = [&](const int column) { return rom.frame(p, column); };       // 0..2 targets, 3 g, 4 h, 5..9 biquad coefficients
            const auto filterNoise = [&](const int in) { au.filterNoise(in, k(5), k(6), k(7), k(8), k(9)); };
            const auto vowelRest = [&](const int32_t level) { return limit(wrap56(fromWord(0x7ffff8) - fromWord(level))); };
            switch(p)
            {
            case 0: au.copyNoise(); break;
            case 1:
            {
                for(int i = 0; i < 2; ++i) o44(i, limit(mpy(-limit(mpy(k(3), base(i))), vowelRest(r.y(0x23)))));
                duck(r, 3, r.x(0x23));
                au.copyNoise();
                break;
            }
            case 2: case 14:
            {
                const int32_t v = toward(k(1), base(1), env);
                o44(5, v); o44(1, limit(mpy(v, 0x400000)));
                filterNoise(0x30);
                break;
            }
            case 3:
            {
                const int32_t a0v = toward(k(0), base(0), env), a1v = toward(k(1), base(1), env);
                o44(0, a0v); o44(4, a0v); o44(1, a1v); o44(5, a1v);
                filterNoise(0x30);
                break;
            }
            case 4:
            {
                o44(2, limit(mpy(vowelRest(r.y(0x23)), k(3))));
                duck(r, 3, r.x(0x23));
                filterNoise(0x30);
                break;
            }
            case 5:
            {
                const int32_t v = limit(mpy(k(3), vowelRest(r.y(0x23))));
                for(int i = 0; i < 4; ++i) o44(i, v);
                const int32_t w = limit(mpy(k(3), env));
                for(int i = 4; i < 8; ++i) o44(i, w);
                duck(r, 3, r.x(0x23));
                filterNoise(0x30);
                break;
            }
            case 6:
                o44(0, toward(k(0), base(0), env)); o44(1, toward(k(1), base(1), env)); o44(2, toward(k(2), base(2), env));
                au.copyNoise();
                break;
            case 7:
            {
                o44(2, limit(mpy(vowelRest(r.y(0x23)), k(3))));
                o44(6, limit(mpy(vowelRest(env), k(3))));
                filterNoise(0x30);
                duck(r, 3, r.x(0x23));
                break;
            }
            case 8:
                o44(0, toward(k(0), base(0), env)); o44(1, toward(k(1), base(1), env));
                filterNoise(0x10);
                au.crossfade(limit(wrap56(fromWord(env) + fromWord(-0x800000))));
                break;
            case 9:
                o44(0, limit(mpy(-k(3), env)));
                filterNoise(0x10);
                au.crossfade(limit(wrap56(fromWord(env) - fromWord(0x7ffff8))));
                break;
            case 10:
                o44(0, toward(k(0), base(0), env)); o44(1, toward(k(1), base(1), env));
                filterNoise(0x10);
                au.crossfade(limit(wrap56(fromWord(env) - fromWord(0x7ffff8))));
                break;
            case 11:
            {
                for(int i = 0; i < 2; ++i)
                {
                    const int32_t v = limit(mpy(-limit(mpy(k(3), base(i))), vowelRest(r.y(0x23))));
                    o44(4 + i, v);
                    o44(i, limit(mpy(v, 0x400000)));
                }
                duck(r, 4, r.x(0x1f));
                filterNoise(0x30);
                break;
            }
            case 12:
                o44(0, limit(mpy(-k(3), env)));
                o44(2, toward(k(2), base(2), env));
                au.copyNoise();
                break;
            case 13: phoneme13(r, s, rom, au); break;
            case 15: case 18:
            {
                const int32_t a0v = toward(k(0), base(0), env), a1v = toward(k(1), base(1), env), a2v = toward(k(2), base(2), env);
                o44(0, a0v); o44(4, a0v); o44(1, a1v); o44(5, a1v); o44(6, a2v);
                filterNoise(0x30);
                break;
            }
            case 16:
            {
                const int32_t v = toward(k(1), base(1), env);
                o44(1, v); o44(5, v);
                filterNoise(0x30);
                break;
            }
            case 17:
            {
                const int32_t v = toward(k(1), base(1), env);
                o44(5, v); o44(1, limit(mpy(v, k(3))));
                filterNoise(0x30);
                break;
            }
            case 19:
                o44(0, toward(k(0), base(0), env)); o44(1, toward(k(1), base(1), env));
                filterNoise(0x30);
                break;
            default:   // 20
                o44(0, toward(k(0), base(0), env)); o44(1, toward(k(1), base(1), env));
                au.halfNoisePlusVowel();
                filterNoise(0x30);
                au.crossfade(limit(wrap56(fromWord(env) - fromWord(0x7ffff8))));
                break;
            }
        }

        // Phoneme 13: a slow tremolo (its own four-state phase machine y36 / x37 / y37) on the formant offset, and the vowel block ducked.
        template<class Rom, class Audio>
        static void phoneme13(Record& r, Scratch& s, const Rom& rom, Audio& au)
        {
            const int32_t env = r.y(0x1f);
            const int32_t phase = r.y(0x36);
            int stage = phase < 2 ? 1 : phase == 2 ? 2 : phase == 3 ? 3 : 4;
            bool done = false;
            if(stage == 1)
            {
                if(r.x(0x37) >= 0x7eb852) { r.x(0x37) = 0x7fffac; r.y(0x36) = 2; stage = 2; }
                else { r.x(0x37) = limit(wrap56(fromWord(r.x(0x37)) + fromWord(0x28f5c))); done = true; }
            }
            if(!done && stage == 2)
            {
                if(r.y(0x37) > 0) { r.y(0x37) = r.y(0x37) - 1; done = true; }
                else { r.y(0x37) = 0xf; r.y(0x36) = 3; stage = 3; }
            }
            if(!done && stage == 3)
            {
                if(r.x(0x37) > 0x28f5c) { r.x(0x37) = limit(wrap56(fromWord(r.x(0x37)) - fromWord(0x28f5c))); done = true; }
                else { r.x(0x37) = 0; r.y(0x36) = 4; stage = 4; }
            }
            if(!done && stage == 4)
            {
                if(r.y(0x37) > 0) r.y(0x37) = r.y(0x37) - 1;
                else { r.y(0x37) = 0xf; r.y(0x36) = 1; }
            }
            s.x[0x44] = limit(mpy(-rom.frame(13, 3), limit(mpy(r.x(0x37), env))));
            s.x[0x46] = toward(rom.frame(13, 2), s.x[0x42], env);
            const int32_t gain = limit(wrap56(fromWord(0x7fffac) - mpy(rom.frame(13, 4), env)));
            au.copyNoiseScaleVowel(gain);
            if(r.x(0x1f) == 5) r.y(0x28) = 2;
        }

        // ---- formant banks ----------------------------------------------------------------------------------------------------------------
        // One resonator pair of coefficients for the block (linear interpolation from the previous block's), into Y:$10..$2f.
        template<class Rom>
        static void interpolate(Record& r, Scratch& s, const Rom& rom, const int k, const bool noise)
        {
            static constexpr int32_t cosineScale[4] = {sext24(0x8074b7), sext24(0x80af13), sext24(0x80e96e), sext24(0x815e23)};
            const int32_t x1 = limit(wrap56(fromWord(s.x[size_t((noise ? 0x48 : 0x44) + k)]) + fromWord(s.x[size_t(0x40 + k)])));
            const int32_t index = a1(mpy(x1, 0x614)), gainIndex = a1(mpy(x1, 0x620));
            const int32_t cosine = rom.x((formantCosineBase + uint32_t(index)) & 0xffffff);
            const Acc product = mpy(cosine, cosineScale[k]);
            const Acc gain = fromWord(rom.y((formantGainBase + formantGainStride * uint32_t(k) + uint32_t(gainIndex)) & 0xffffff));
            const int slot = 0x29 + 2 * k;
            const int32_t oldA = noise ? r.y(slot) : r.x(slot), oldB = noise ? r.y(slot + 1) : r.x(slot + 1);
            const int32_t newA = limit(gain), newB = limit(product);
            const int32_t stepA = limit(wrap56(gain - fromWord(oldA))), stepB = limit(wrap56(product - fromWord(oldB)));
            (noise ? r.y(slot) : r.x(slot)) = newA;
            (noise ? r.y(slot + 1) : r.x(slot + 1)) = newB;
            Acc a = fromWord(oldA), b = fromWord(oldB);
            for(int j = 0; j < 16; ++j)
            {
                s.y[size_t(0x10 + 2 * j)] = limit(a);
                a = mac(a, stepA, 0x80000);
                s.y[size_t(0x11 + 2 * j)] = limit(b);
                b = mac(b, 0x80000, stepB);
            }
        }

        // A second-order resonator over 16 samples with the interpolated coefficient pairs (X lane: the output replaces the block).
        static void resonatorX(Scratch& s, int in, int out, Acc& b, int32_t& y1, const int32_t pole)
        {
            int r4 = 0x10;
            int32_t x0 = s.x[size_t(in++)], y0 = s.y[size_t(r4++)];
            Acc a = mpy(y0, x0);
            x0 = limit(b); y0 = s.y[size_t(r4++)];
            a = mac(a, -y0, x0);
            a = mac(a, -y0, x0);
            a = mac(a, -y1, pole);
            x0 = s.x[size_t(in++)]; y0 = s.y[size_t(r4++)];
            y1 = limit(b); b = a;
            for(int n = 1; n < 16; ++n)
            {
                const Acc previous = a;
                a = mpy(y0, x0);
                x0 = limit(previous); y0 = s.y[size_t(r4++)];
                a = mac(a, -y0, x0);
                s.x[size_t(out++)] = x0;
                a = mac(a, -y0, x0);
                a = mac(a, -y1, pole);
                x0 = s.x[size_t(in++)]; y0 = s.y[size_t(r4++)];
                y1 = limit(b); b = a;
            }
            s.x[size_t(out++)] = limit(a);
        }

        // The same resonator in the noise bank: its output is added to the accumulator block at `out`.
        static void resonatorY(Scratch& s, const int in0, int out, Acc& a, int32_t& y1, const int32_t pole)
        {
            int in = in0, r4 = 0x10;
            int32_t x0 = s.x[size_t(in++)], y0 = s.y[size_t(r4++)];
            Acc b = fromWord(s.x[size_t(--out)]);
            for(int n = 0; n < 16; ++n)
            {
                const Acc previous = a;
                a = mpy(y0, x0);
                x0 = limit(previous); y0 = s.y[size_t(r4++)];
                a = mac(a, -y0, x0);
                s.x[size_t(out++)] = limit(b);
                a = mac(a, -y0, x0);
                b = fromWord(s.x[size_t(out)]);
                a = mac(a, -y1, pole);
                y1 = x0;
                b = wrap56(b + a);
                x0 = s.x[size_t(in++)]; y0 = s.y[size_t(r4++)];
            }
            s.x[size_t(out++)] = limit(b);
        }

        template<class Rom>
        static void formantBank(Record& r, Scratch& s, const Rom& rom)
        {
            static constexpr int32_t pole[4] = {0x7f1766, 0x7ea3b7, 0x7e3072, 0x7d4b22};
            for(int k = 0; k < 4; ++k)
            {
                interpolate(r, s, rom, k, false);
                Acc b = fromWord(r.x(0x14 + 2 * k));
                int32_t y1 = r.x(0x15 + 2 * k);
                resonatorX(s, (k & 1) ? 0x30 : 0x10, (k & 1) ? 0x10 : 0x30, b, y1, pole[k]);
                r.x(0x14 + 2 * k) = limit(b); r.x(0x15 + 2 * k) = y1;
            }
            for(int i = 0; i < 16; ++i) s.x[size_t(0x30 + i)] = 0;
            for(int k = 0; k < 4; ++k)
            {
                interpolate(r, s, rom, k, true);
                Acc a = fromWord(r.y(0x14 + 2 * k));
                int32_t y1 = r.y(0x15 + 2 * k);
                resonatorY(s, 0x20, 0x30, a, y1, pole[k]);
                r.y(0x14 + 2 * k) = limit(a); r.y(0x15 + 2 * k) = y1;
            }
        }

        // ---- level, mix, fixed biquad, output --------------------------------------------------------------------------------------------
        template<class Rom>
        static void outputStage(Record& r, Scratch& s, const Rom& rom, WordBlock& out)
        {
            r.x(-0x1d) = 0x19999a;
            // the energy of the vowel block: b a fast leaky sum of squares, a its slow smoothing (leak from the pitch increment)
            const int32_t leak = limit(wrap56(fromWord(r.y(0x11)) + fromWord(0x20c5)));
            Acc b = r.pair(0x10), a = r.pair(0x12);
            int32_t x0 = s.x[0x10];
            for(int i = 0; i < 16; ++i)
            {
                int32_t x1 = limit(b);
                b = mac(b, x0, x0);
                b = mac(b, -x1, leak);
                x0 = s.x[size_t(0x11 + i)];
                const Acc held = a;
                a = mac(a, x1, leak);
                x1 = limit(held);
                a = mac(a, -x1, leak);
            }
            r.x(0x10) = limit(b); r.y(0x10) = wrap24(a0(b));
            r.x(0x12) = limit(a); r.y(0x12) = wrap24(a0(a));
            // the vowel's gain: about 1 / sqrt(energy), from the mantissa curve and the octave table
            a = withHiWord(a, hiBits(a) | 1);
            b = fromWord(clb(a));
            a = normf(a1(b), a);
            x0 = a1(a);
            const int32_t curve = a1(mpy(x0, 0x200));
            b = wrap56(-b);
            b = withA0(b, u24(rom.x((0x1444c6 + uint32_t(curve)) & 0xffffff)));
            b = asl(b, 17);
            a = fromWord(0x600000);
            a = wrap56(a - b);
            if(a < 0) a = 0;
            a = asr(a, 7);
            a = rnd(a);
            b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            a = wrap56(-a);
            const int32_t fraction = a1(a), octaves = a1(b);
            a = fromWord(rom.x((0x1407ff + uint32_t(fraction)) & 0xffffff));
            b = asr(a, octaves & 0x3f);
            b = asl(b, 12);
            s.y[0xff] = limit(b);

            // levels: the vowel (y23 x y27 x the gain), the consonant (y1f), each ramped over the block
            x0 = 0x7ffff8;
            if(r.x(0x23) != 1) x0 = limit(asl(fromWord(r.y(0xaf)), 8));
            a = mpy(r.y(0x23), x0);
            x0 = limit(a);
            a = mpy(r.y(0x27), x0);
            r.y(0x23) = limit(a);
            a = mpy(s.y[0xff], limit(a));
            b = fromWord(r.y(0x1f));
            const int32_t oldVowel = r.y(0x26), oldConsonant = r.x(0x26);
            const int32_t vowelTarget = limit(a), consonantTarget = limit(b);
            const int32_t vowelStep = limit(wrap56(a - fromWord(oldVowel))), consonantStep = limit(wrap56(b - fromWord(oldConsonant)));
            r.y(0x26) = vowelTarget; r.x(0x26) = consonantTarget;
            a = fromWord(oldVowel); b = fromWord(oldConsonant);
            for(int j = 0; j < 16; ++j)
            {
                s.y[size_t(0x10 + 2 * j)] = limit(a);
                a = mac(a, vowelStep, 0x80000);
                s.y[size_t(0x11 + 2 * j)] = limit(b);
                b = mac(b, 0x80000, consonantStep);
            }
            const int32_t consonantVolume = r.x(0x25);
            for(int i = 0; i < 16; ++i)
            {
                Acc v = mpy(s.y[size_t(0x10 + 2 * i)], s.x[size_t(0x10 + i)]);
                v = asl(v, 12);
                const int32_t noise = limit(mpy(s.x[size_t(0x30 + i)], consonantVolume));
                v = mac(v, s.y[size_t(0x11 + 2 * i)], noise);
                s.x[size_t(0x20 + i)] = limit(v);
            }
            coefficients(s, 0x3fffd6, sext24(0x941206), 0x2e6f69, sext24(0x8b8d50), 0x372839);
            biquad(r, s, 0x20, 0x30, 0x34);
            for(size_t i = 0; i < 16; ++i) { out[2 * i] = s.x[0x30 + i]; out[2 * i + 1] = s.x[0x30 + i]; }
        }

        // ---- the float voice ---------------------------------------------------------------------------------------------------------------
        static float clampF(const float v) { constexpr float m = 8388607.0f / 8388608.0f; return v < -1.0f ? -1.0f : (v > m ? m : v); }
        static constexpr float kW = 1.0f / 8388608.0f;

        // The biquad of the consonant noise and of the output: y = clip(2 (c0 x + c1 x1 + c2 x2 - c3 y1 - c4 y2)); st = x1, x2, y1, y2.
        static void biquadFloat(const float* __restrict in, float* __restrict out, float* __restrict st, const int32_t c0, const int32_t c1, const int32_t c2,
                                const int32_t c3, const int32_t c4)
        {
            FNA_MM_FLOAT_FAST
            const float b0 = 2.0f * float(c0) * kW, b1 = 2.0f * float(c1) * kW, b2 = 2.0f * float(c2) * kW, a1v = 2.0f * float(c3) * kW, a2v = 2.0f * float(c4) * kW;
            float x1 = st[0], x2 = st[1], y1 = st[2], y2 = st[3];
            for(int i = 0; i < 16; ++i)
            {
                const float x = in[i];
                const float y = clampF(b0 * x + b1 * x1 + b2 * x2 - a1v * y1 - a2v * y2);
                out[i] = y;
                x2 = x1; x1 = x; y2 = y1; y1 = y;
            }
            st[0] = x1; st[1] = x2; st[2] = swave::flushLane(y1); st[3] = swave::flushLane(y2);
        }

        // The float audio of a consonant frame: the vowel, the filtered-noise copy and the noise blocks.
        struct FloatAudio
        {
            Record& r; float* vowel; float* copy; float* noise;
            void copyNoise() { for(int i = 0; i < 16; ++i) copy[i] = noise[i]; }
            void filterNoise(const int in, const int32_t c0, const int32_t c1, const int32_t c2, const int32_t c3, const int32_t c4)
            {
                biquadFloat(in == 0x10 ? vowel : noise, copy, &r.fs[kNoiseBq], c0, c1, c2, c3, c4);
            }
            void crossfade(const int32_t x1)
            {
                const float e = float(r.y(0x1f)) * kW, g = float(x1) * kW;
                for(int i = 0; i < 16; ++i) vowel[i] = clampF(copy[i] * e + vowel[i] * g);
            }
            void halfNoisePlusVowel() { for(int i = 0; i < 16; ++i) noise[i] = clampF(0.5f * noise[i] + vowel[i]); }
            void copyNoiseScaleVowel(const int32_t gain)
            {
                const float g = float(gain) * kW;
                for(int i = 0; i < 16; ++i) { copy[i] = noise[i]; vowel[i] *= g; }
            }
        };

        // One formant's coefficient ramps (the integer control of interpolate(), as floats): A the input gain, B the cosine term, 16 samples.
        template<class Rom>
        static void coefficientsFloat(Record& r, Scratch& s, const Rom& rom, const int k, const bool noise, float* A, float* B)
        {
            static constexpr int32_t cosineScale[4] = {sext24(0x8074b7), sext24(0x80af13), sext24(0x80e96e), sext24(0x815e23)};
            const int32_t x1 = limit(wrap56(fromWord(s.x[size_t((noise ? 0x48 : 0x44) + k)]) + fromWord(s.x[size_t(0x40 + k)])));
            const int32_t index = a1(mpy(x1, 0x614)), gainIndex = a1(mpy(x1, 0x620));
            const int32_t cosine = rom.x((formantCosineBase + uint32_t(index)) & 0xffffff);
            const Acc product = mpy(cosine, cosineScale[k]);
            const Acc gain = fromWord(rom.y((formantGainBase + formantGainStride * uint32_t(k) + uint32_t(gainIndex)) & 0xffffff));
            const int slot = 0x29 + 2 * k;
            const int32_t oldA = noise ? r.y(slot) : r.x(slot), oldB = noise ? r.y(slot + 1) : r.x(slot + 1);
            const int32_t stepA = limit(wrap56(gain - fromWord(oldA))), stepB = limit(wrap56(product - fromWord(oldB)));
            (noise ? r.y(slot) : r.x(slot)) = limit(gain);
            (noise ? r.y(slot + 1) : r.x(slot + 1)) = limit(product);
            // a ramp from the old value over the 16 samples: start + j x step / 16 (two multiplies for the block, then adds)
            const float a0 = float(oldA) * kW, da = float(stepA) * (kW * 0.0625f), b0 = 2.0f * float(oldB) * kW, db = 2.0f * float(stepB) * (kW * 0.0625f);
            for(int j = 0; j < 16; ++j) { A[j] = a0 + float(j) * da; B[j] = b0 + float(j) * db; }
        }

        // The resonators: y[n] = A x[n] - 2 B y[n-1] - p y[n-2] (st: y[n-1], y[n-2] a resonator), fused four a sample in renderFloat.

        template<class Rom>
        static void renderFloat(Record& r, const Rom& rom, const Acc increment, WordBlock& out)
        {
            Scratch s{Scratch::Uninit{}};   // every word the float voice reads is written first (checked with the scratch filled with garbage: same output)
            for(int i = 0x44; i <= 0x4b; ++i) s.x[size_t(i)] = 0;
            s.y[0x10] = limit(increment);
            r.y(0x11) = limit(increment);
            formantBases(r, s);
            stepTrain<Rom, true>(r, s, rom, increment);
            // the noise (exact Fibonacci words) and the excitation: noise x VOIC / 512 + pulse ring x (VOIC - 1) / 2; the noise block keeps noise / 8
            alignas(16) float vowel[16], copy[16], noise[16];
            {
                uint32_t bw = u24(r.x(0x1e)), xw = u24(r.y(0x1e));
                int32_t words[16];
                for(int k = 0; k < 8; ++k)
                {
                    bw = (bw + xw) & 0xffffff;
                    const uint32_t held = xw;
                    xw = bw;
                    words[2 * k] = sext24(bw);
                    const uint32_t aw = (held + xw) & 0xffffff;
                    xw = aw;
                    words[2 * k + 1] = sext24(aw);
                }
                r.x(0x1e) = sext24(xw); r.y(0x1e) = sext24(bw);
                Acc ya = fromWord(r.y(7));
                const float noiseLevel = float(limit(asr(ya, 9))) * kW;
                ya = asr(wrap56(ya + fromWord(-0x800000)), 1);
                const float pulseLevel = float(limit(ya)) * kW;
                const float* const ring = &r.fs[kVoRing + size_t(r.y(0xd) - swave::ringBase)];
                for(int i = 0; i < 16; ++i)
                {
                    const float n = float(words[i]) * kW;
                    vowel[i] = clampF(n * noiseLevel + pulseLevel * ring[i]);
                    noise[i] = n * 0.125f;
                }
            }
            envelopes(r);
            FloatAudio au{r, vowel, copy, noise};
            frameWith(r, s, rom, au);
            // the formant banks: four resonators in cascade on the vowel, four in parallel on the filtered noise. One loop a bank, the four resonators of a
            // sample side by side (their recurrences are independent: the core overlaps them instead of running four 16-step chains one after the other)
            static constexpr int32_t pole[4] = {0x7f1766, 0x7ea3b7, 0x7e3072, 0x7d4b22};
            alignas(16) float A[4][16], B[4][16];
            const float p0 = float(pole[0]) * kW, p1 = float(pole[1]) * kW, p2 = float(pole[2]) * kW, p3 = float(pole[3]) * kW;
            for(int k = 0; k < 4; ++k) coefficientsFloat(r, s, rom, k, false, A[k], B[k]);
            {
                FNA_MM_FLOAT_FAST
                float* const st = &r.fs[kVowelRes];
                float a1 = st[0], a2 = st[1], b1 = st[2], b2 = st[3], c1 = st[4], c2 = st[5], d1 = st[6], d2 = st[7];
                for(int n = 0; n < 16; ++n)
                {
                    const float ya = A[0][n] * vowel[n] - B[0][n] * a1 - p0 * a2;
                    a2 = a1; a1 = ya;
                    const float yb = A[1][n] * clampF(ya) - B[1][n] * b1 - p1 * b2;
                    b2 = b1; b1 = yb;
                    const float yc = A[2][n] * clampF(yb) - B[2][n] * c1 - p2 * c2;
                    c2 = c1; c1 = yc;
                    const float yd = A[3][n] * clampF(yc) - B[3][n] * d1 - p3 * d2;
                    d2 = d1; d1 = yd;
                    vowel[n] = clampF(yd);
                }
                st[0] = swave::flushLane(a1); st[1] = swave::flushLane(a2); st[2] = swave::flushLane(b1); st[3] = swave::flushLane(b2);
                st[4] = swave::flushLane(c1); st[5] = swave::flushLane(c2); st[6] = swave::flushLane(d1); st[7] = swave::flushLane(d2);
            }
            for(int k = 0; k < 4; ++k) coefficientsFloat(r, s, rom, k, true, A[k], B[k]);
            float acc[16];
            {
                FNA_MM_FLOAT_FAST
                float* const st = &r.fs[kNoiseRes];
                float a1 = st[0], a2 = st[1], b1 = st[2], b2 = st[3], c1 = st[4], c2 = st[5], d1 = st[6], d2 = st[7];
                for(int n = 0; n < 16; ++n)
                {
                    const float x = copy[n];
                    const float ya = A[0][n] * x - B[0][n] * a1 - p0 * a2;
                    const float yb = A[1][n] * x - B[1][n] * b1 - p1 * b2;
                    const float yc = A[2][n] * x - B[2][n] * c1 - p2 * c2;
                    const float yd = A[3][n] * x - B[3][n] * d1 - p3 * d2;
                    a2 = a1; a1 = ya; b2 = b1; b1 = yb; c2 = c1; c1 = yc; d2 = d1; d1 = yd;
                    acc[n] = clampF(clampF(clampF(clampF(ya) + yb) + yc) + yd);
                }
                st[0] = swave::flushLane(a1); st[1] = swave::flushLane(a2); st[2] = swave::flushLane(b1); st[3] = swave::flushLane(b2);
                st[4] = swave::flushLane(c1); st[5] = swave::flushLane(c2); st[6] = swave::flushLane(d1); st[7] = swave::flushLane(d2);
            }
            // the energy and the vowel's gain (the integer control path on the vowel's words)
            r.x(-0x1d) = 0x19999a;
            const int32_t leak = limit(wrap56(fromWord(r.y(0x11)) + fromWord(0x20c5)));
            Acc b = r.pair(0x10), a = r.pair(0x12);
            for(int i = 0; i < 16; ++i)
            {
                const int32_t x0 = floatToWord(vowel[i]);
                int32_t x1 = limit(b);
                b = mac(b, x0, x0);
                b = mac(b, -x1, leak);
                const Acc held = a;
                a = mac(a, x1, leak);
                x1 = limit(held);
                a = mac(a, -x1, leak);
            }
            r.x(0x10) = limit(b); r.y(0x10) = wrap24(a0(b));
            r.x(0x12) = limit(a); r.y(0x12) = wrap24(a0(a));
            a = withHiWord(a, hiBits(a) | 1);
            b = fromWord(clb(a));
            a = normf(a1(b), a);
            const int32_t curve = a1(mpy(a1(a), 0x200));
            b = wrap56(-b);
            b = withA0(b, u24(rom.x((0x1444c6 + uint32_t(curve)) & 0xffffff)));
            b = asl(b, 17);
            a = fromWord(0x600000);
            a = wrap56(a - b);
            if(a < 0) a = 0;
            a = asr(a, 7);
            a = rnd(a);
            b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            a = wrap56(-a);
            const int32_t fraction = a1(a), octaves = a1(b);
            a = fromWord(rom.x((0x1407ff + uint32_t(fraction)) & 0xffffff));
            b = asr(a, octaves & 0x3f);
            b = asl(b, 12);
            const int32_t vowelGain = limit(b);
            // the levels (vowel: y23 x y27 x the gain; consonant: y1f), ramped over the block
            int32_t x0 = 0x7ffff8;
            if(r.x(0x23) != 1) x0 = limit(asl(fromWord(r.y(0xaf)), 8));
            a = mpy(r.y(0x23), x0);
            x0 = limit(a);
            a = mpy(r.y(0x27), x0);
            r.y(0x23) = limit(a);
            a = mpy(vowelGain, limit(a));
            b = fromWord(r.y(0x1f));
            const int32_t oldVowel = r.y(0x26), oldConsonant = r.x(0x26);
            const int32_t vowelStep = limit(wrap56(a - fromWord(oldVowel))), consonantStep = limit(wrap56(b - fromWord(oldConsonant)));
            r.y(0x26) = limit(a); r.x(0x26) = limit(b);
            const float consonantVolume = float(r.x(0x25)) * kW;
            alignas(16) float mixed[16], result[16];
            for(int i = 0; i < 16; ++i)
            {
                const float vl = (float(oldVowel) + float(i) * 0.0625f * float(vowelStep)) * kW;
                const float cl = (float(oldConsonant) + float(i) * 0.0625f * float(consonantStep)) * kW;
                mixed[i] = clampF(4096.0f * vl * vowel[i] + cl * clampF(acc[i] * consonantVolume));
            }
            biquadFloat(mixed, result, &r.fs[kOutBq], 0x3fffd6, sext24(0x941206), 0x2e6f69, sext24(0x8b8d50), 0x372839);
            for(size_t i = 0; i < 16; ++i) { const int32_t w = floatToWord(result[i] * kOutputLevel); out[2 * i] = w; out[2 * i + 1] = w; }
        }

        // ---- the trigger's per-phoneme setup: the row of the phoneme table (17 words, docs/MACHINES.md (VO-6 (Monomachine) machine DSP review)) written to the envelope words ----------
        template<class Rom>
        static void setup(Record& r, const Rom& rom, const int phoneme, const int32_t timing)
        {
            VO6_COV(phoneme);
            const auto col = [&](const int c) { return rom.setup(phoneme, c); };
            r.x(0x20) = col(0);
            if(col(1) != 0) r.y(0x20) = timing;
            r.x(0x21) = col(2); r.y(0x21) = col(3); r.x(0x22) = col(4);
            r.x(0x24) = col(6) != 0 ? limit(wrap56(fromWord(timing) + fromWord(col(5)))) : col(5);
            r.y(0x24) = col(7);
            if(col(8) != 0) r.x(0x23) = 1;
            if(col(9) != 0) r.y(0x25) = limit(mpy(r.y(0xaf), 0x89));
            if(col(10) != 0)
            {
                // the voice switch (V-SW): below 64 the vowel is held back and then faded out, from 64 up it stays
                Acc a = wrap56(fromWord(r.y(6)) + fromWord(0x8000));
                a = withHiWord(a, hiBits(a) >> 16);
                a = rnd(a);
                const bool low = !geAcc(a, fromWord(0x40));
                r.x(0x27) = low ? 1 : 3;
                if(col(11) != 0) r.y(0x27) = low ? col(11) : 0x7ffff8;
            }
            if(col(12) == 1) r.x(0x28) = col(13);
            else if(col(12) == 2) r.x(0x28) = limit(wrap56(fromWord(timing) + fromWord(col(13))));
            r.x(0x25) = col(14) != 0 ? limit(mac(fromWord(col(15)), col(16), r.y(0xa))) : col(15);
        }
    };
}
