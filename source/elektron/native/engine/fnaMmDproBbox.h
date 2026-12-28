#pragma once
// Monomachine DPRO-BBOX (machine descriptor 7, P:$1474e9 init, $1474ed trigger, $14752b render; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): a one-shot sample player over
// the 24 recorded samples of the machine's ROM (DproAudio). The note picks the sample (the pitch word modulo 24 semitone steps), the knobs set the
// start offset, the pitch of the replay, a repeat count and rate, and the position stream is interpolated and decimated by the filter of SID-6581
// (runDecimator, output shift 7). Recovered from the OS 1.32B routine in the DSP56300 interpreter, written independently.
//
// Record words: y1 the note (pitch word, 2048 per octave), y4 PTCH (pitch offset), y5 SKIP (start offset within the sample), y8 repeats (the count is
// y8 / 2^16 after an offset), y9 repeat rate; y10 and y11 the replay position (two words, swapped each block while repeats remain: a quirk of the
// original), y12/y13 the position increment, y14 the sample's start address plus offset, y15 the sample's usable length, y16 the "still playing" gate
// (0x7fffff or 0), y19 the repeats left, y1a the repeat phase, y1b the semitone octave, y1e..y22 the filter state.
#include "fnaMmDproCore.h"

namespace fna::mm
{
    struct DproBbox
    {
        // The float voice's output level relative to the original's word scale (one place for the later move to plug-in levels).
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r)
        {
            r.y(0x10) = 0; r.y(0x11) = 0;
            for(size_t i = 0; i < 5; ++i) r.fs[i] = 0.0f;   // the float voice's filter state
        }

        static void trigger(Record& r, const DproAudio& audio)
        {
            int64_t a = fromWord(r.y(1));
            a = addWord(a, 0x55);
            int32_t x0 = limitWord(a);
            a = mulSS(x0, 0xc000);
            x0 = limitWord(a);
            a = mulSS(x0, 0x55559);
            int32_t x1 = limitWord(a);
            r.y(0x1b) = limitWord(a);
            a = mulSS(x1, 0xc);
            x1 = int32_t(loWord(a));                                  // move a0,x1 (the low word, as an unsigned 24-bit pattern in the register)
            a = fromWord(x0);
            a = wrap56(a - fromWord(sext24(uint32_t(x1))));
            const uint32_t n = uint32_t(hiWord(a)) & 0xffffff;      // the sample number: the note modulo 24
            x0 = audio.y(DproAudio::startBase + n);
            int64_t b = fromWord(audio.y(DproAudio::startBase + 1 + n));
            b = addWord(b, -1);
            b = wrap56(b - fromWord(x0));
            int32_t y0 = r.y(5);
            const int32_t y1 = limitWord(b);
            a = mulSS(y1, y0);
            a = dpro::lsrHigh(a, 1);
            y0 = limitWord(a);
            a = wrap56(a + fromWord(x0));
            r.y(0x14) = limitWord(a);
            b = wrap56(b - fromWord(y0));
            r.y(0x15) = limitWord(b);
            r.y(0x16) = 0x7fffff;
            r.y(0x10) = 0; r.y(0x11) = 0;
            a = fromWord(r.y(8));
            a = addWord(a, 0x8000);
            y0 = limitWord(a);
            a = mulSS(y0, 0x80);
            if(swave::geAcc(a, fromWord(0x7f))) a = fromWord(0x7fffff);
            r.y(0x19) = limitWord(a);
            r.y(0x1a) = 0x7fffff;
        }

        static void render(Record& r, const int64_t, const DproTables& t, int32_t* const out, const bool floatPath = false)
        {
            // ---- the replay increment from the note's octave, the PTCH word and the tuning depth word ----------------------------------------
            int64_t a = mulSS(r.y(0x1b), 0x200);
            a = withA1(a, wrap24(int64_t(loWord(a))));
            int32_t x0 = r.y(-0xa);
            a = wrap56(a + mulSS(x0, 0xb000));
            a = addWord(a, -0x5800);
            x0 = r.y(4);
            a = wrap56(a + mulSS(0x2000, x0));
            a = addWord(a, 0xd00);
            int64_t b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            const uint32_t index = uint32_t(limitWord(a)) & 0xffffff;
            x0 = limitWord(b);
            a = fromWord((*t.increment)[size_t(index) & 0x7ff]);
            a = asr(a, 10);
            a = dpro::aslCount(a, x0);
            x0 = limitWord(a);
            a = mulSS(0x1d22a, x0);
            a = asr(a, 3);
            a = mul48(0x2f8e, hiWord(a), int32_t(loWord(a)));
            r.y(0x12) = hiWord(a);
            r.y(0x13) = wrap24(int64_t(loWord(a)));
            // ---- repeats: the phase of the repeat clock y1a counts down by y9 * 6 + 0xc00 ------------------------------------------------------
            b = 0;
            b = withA1(b, r.y(0x10));
            b = withA0(b, uint32_t(r.y(0x11)));
            a = fromWord(r.y(0x19));
            if(a != 0)
            {
                x0 = r.y(9);
                a = mulSS(x0, 0x060000);                                 // `move #$6,x1`: the short immediate is left-justified
                a = addWord(a, 0xc00);
                const int32_t x1 = hiWord(a);
                a = fromWord(r.y(0x1a));
                a = wrap56(a - fromWord(x1));
                const bool negative = a < 0;
                if(negative) { a = fromWord(0x7fffff); b = 0; }
                r.y(0x1a) = limitWord(a);
                if(negative)
                {
                    a = fromWord(r.y(0x19));
                    a = addWord(a, -1);
                    r.y(0x19) = limitWord(a);
                    r.y(0x16) = 0x7fffff;
                }
                r.y(0x10) = wrap24(int64_t(loWord(b)));                  // b0 and b1 stored crosswise: the original swaps the two words here
                r.y(0x11) = hiWord(b);
            }
            // ---- the position stream: 64 positions (integer, fraction) -------------------------------------------------------------------------
            a = withA1(0, r.y(0x12));
            a = withA0(a, uint32_t(r.y(0x13)));
            int32_t phaseX[2 * dpro::lane];
            for(size_t i = 0; i < dpro::lane; ++i)
            {
                phaseX[2 * i] = hiWord(b);
                phaseX[2 * i + 1] = wrap24(int64_t(loWord(b)));
                b = wrap56(b + a);
            }
            if(r.y(0x16) != 0) { r.y(0x10) = hiWord(b); r.y(0x11) = wrap24(int64_t(loWord(b))); }
            // ---- the sample lane ------------------------------------------------------------------------------------------------------------------
            const uint32_t base = uint32_t(r.y(0x14)) & 0xffffff;
            int32_t laneY[dpro::lane];
            const auto audio = [&](const uint32_t address) { return t.audio->y(address); };
            for(size_t i = 0; i < dpro::lane; ++i)
            {
                int64_t position = fromWord(phaseX[2 * i]);
                const int32_t limit = r.y(0x15);
                position = dpro::lsrHigh(position, 1);
                // cmp y0,b: the "less than" condition keeps the gate word, the carry (an unsigned borrow) is what the original rotates into a1
                const bool lessThan = !swave::geAcc(position, fromWord(limit));
                const bool carry = u56(position) < u56(fromWord(limit));
                if(!lessThan) r.y(0x16) = 0;
                const uint32_t n0 = uint32_t(limitWord(position)) & 0xffffff;
                position = wrap56(position + (int64_t(carry ? 1 : 0) << 24));
                const uint32_t n3 = uint32_t(limitWord(position)) & 0xffffff;
                const int32_t sample = limitWord(dpro::interpolate(audio, base, n0, n3, carry, phaseX[2 * i + 1]));
                laneY[i] = limitWord(mulSS(sample, r.y(0x16)));
            }
            // ---- the decimating filter (shift 7, state y1e..y22) ----------------------------------------------------------------------------------
            DecimatorState state{{r.y(0x1e), r.y(0x1f), r.y(0x20), r.y(0x21), r.y(0x22)}};
            if(floatPath) dpro::decimateFloat(*t.filter, &r.fs[0], state, laneY, 7, out, kOutputLevel); else dpro::decimate(*t.filter, state, laneY, 7, out);
            r.y(0x1e) = state.w[0]; r.y(0x1f) = state.w[1]; r.y(0x20) = state.w[2]; r.y(0x21) = state.w[3]; r.y(0x22) = state.w[4];
        }
    };
}
