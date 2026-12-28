#pragma once
// Monomachine DPRO-WAVE (machine descriptor 6, P:$1473a2 init, $1473aa trigger, $1473b8 render; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): a wavetable
// oscillator over the 12-bit wave blocks of the machine's ROM (DproAudio), with a phase-distortion fold, an optional loop restart counted in
// blocks, and the decimating filter of SID-6581 (runDecimator) at four times the output rate. Recovered from the OS 1.32B routine in the
// DSP56300 interpreter, written independently.
//
// Record words (offsets from the track record): y4 WAVE (block number in 256-word steps), y5 and y6 distortion (a fixed offset and a sweep rate
// added to the phase fold word y17 every block), y7 trigger option (>= 0.5 restarts the fold at a trigger), y8 mode (below 1/3: free; 1/3..2/3: loop restart
// by y9; above: restart count from the neighbour track's pitch), y9 restart rate, y10 and y11 the phase (integer and fraction), y12 and y13 the phase
// increment, y14 the block's base address, y17 and y18 the fold phase, y19 the restart counter, y1f, y20, y21 the fold limit, y28..y2c the filter.
#include "fnaMmDproCore.h"

namespace fna::mm
{
    struct DproWave
    {
        // The float voice's output level relative to the original's word scale (one place for the later move to plug-in levels).
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r)
        {
            r.y(0x10) = 0; r.y(0x11) = 0; r.y(0x17) = 0; r.y(0x18) = 0;
            for(size_t i = 0; i < 5; ++i) r.fs[i] = 0.0f;   // the float voice's filter state
            r.x(-0x1d) = 0x100000;                                 // `move #$10,x1`: short immediate, left-justified
        }
        static void trigger(Record& r, const DproAudio&) { trigger(r); }   // the lifecycle passes the tables to every trigger
        static void trigger(Record& r)
        {
            r.y(0x19) = 0;
            if(!(u56(fromWord(r.y(7))) < u56(fromWord(0x400000)))) { r.y(0x17) = 0; r.y(0x18) = 0; }   // bcs: only an unsigned word below 0.5 keeps the fold
        }

        static void render(Record& r, const int64_t increment, const DproTables& t, int32_t* const out, const bool floatPath = false)
        {
            // ---- the phase increment: the dispatcher's 56-bit increment times 0x2f8e (48 x 24 bit) --------------------------------
            int64_t a = mul48(0x2f8e, hiWord(increment), int32_t(loWord(increment)));
            r.y(0x12) = hiWord(a);
            r.y(0x13) = wrap24(int64_t(loWord(a)));
            // ---- restart counter: how many blocks until the phase restarts ------------------------------------------------------
            a = fromWord(r.y(8));
            bool skip = !swave::geAcc(a, fromWord(0x2aaaaa));                 // y8 < 1/3: no restart counting
            if(!skip)
            {
                if(!swave::geAcc(a, fromWord(0x555555)))                      // 1/3 .. 2/3: the rate word y9
                {
                    a = fromWord(r.y(9));
                    if(a == 0) skip = true;
                    else
                    {
                        a = mulSS(r.y(9), 0x1a00);
                        a = addWord(a, 0x1000);
                    }
                }
                else                                                   // above 2/3: the neighbour track's pitch word
                {
                    a = fromWord(r.x(-1));
                    if(a == 0) a = fromWord(r.y(-1));
                }
            }
            if(!skip)
            {
                int64_t b = asr(a, 11);
                a = andHigh(a, 0x7ff);
                const uint32_t index = uint32_t(limitWord(a)) & 0xffffff;
                const int32_t octave = limitWord(b);
                a = fromWord((*t.increment)[size_t(index) & 0x7ff]);
                a = asr(a, 10);
                a = dpro::aslCount(a, octave);
                int32_t x0 = limitWord(a);
                a = mulSS(0x20b40, x0);
                a = asl(a, 12);
                x0 = limitWord(a);
                a = fromWord(0xac44);
                bool carry = false;
                for(int i = 0; i < 17; ++i) a = swave::divStep(a, x0, carry);
                a = withA1(a, 0);
                a = asr(a, 4);
                const int32_t limit = wrap24(int64_t(loWord(a)));       // y1
                b = 0;
                b = withA0(b, uint32_t(r.y(0x10)));
                b = withA1(b, r.y(0x11));
                a = fromWord(r.y(0x19));
                a = addWord(a, 1);
                if(swave::geAcc(a, fromWord(limit))) { a = 0; b = 0; }
                r.y(0x19) = limitWord(a);
                r.y(0x10) = wrap24(int64_t(loWord(b)));
                r.y(0x11) = hiWord(b);
            }
            // ---- the phase fold: y17 moves by y6 >> 10 each block; the folded sum with y5 sets the loop length --------------------
            a = withA1(0, r.y(0x17));
            int64_t b = fromWord(r.y(6));
            b = dpro::lsrHigh(b, 10);
            a = wrap56(a + b);
            r.y(0x17) = hiWord(a);
            a = fromWord(r.y(5));
            b = withA1(0, r.y(0x17));
            b = wrap56(b + a);
            if(swave::gtAcc(b, fromWord(0x7fffff)))
            {
                a = withA1(0, -1);
                a = wrap56(a - b);
                if(a < 0) a = wrap56(-a);
                b = a;
            }
            int32_t x0 = limitWord(b);
            b = mulSS(x0, 0x200);
            b = addWord(b, 0x200);
            r.y(0x1f) = hiWord(b);
            r.y(0x20) = wrap24(int64_t(loWord(b)));
            b = dpro::lsrHigh(b, 1);
            r.y(0x21) = hiWord(b);
            // ---- the wave block's base address -----------------------------------------------------------------------------------
            x0 = r.y(4);
            a = mulSS(0x20, x0);
            x0 = limitWord(a);
            a = withA0(a, 0x101d7b);
            a = wrap56(a + mulSS(0x80, x0));
            r.y(0x14) = wrap24(int64_t(loWord(a)));
            // ---- the phase run: 64 phases of (integer, fraction) into the scratch lane -----------------------------------------------
            int32_t phaseX[2 * dpro::lane];
            b = withA1(0, r.y(0x10));
            b = withA0(b, uint32_t(r.y(0x11)));
            a = withA1(0, r.y(0x12));
            a = withA0(a, uint32_t(r.y(0x13)));
            x0 = r.y(0x1f);
            for(size_t i = 0; i < dpro::lane; ++i)
            {
                phaseX[2 * i] = hiWord(b);
                phaseX[2 * i + 1] = wrap24(int64_t(loWord(b)));
                b = wrap56(b + a);
                if(swave::geAcc(b, fromWord(x0))) b = wrap56(b - fromWord(0x200));
            }
            r.y(0x10) = hiWord(b);
            r.y(0x11) = wrap24(int64_t(loWord(b)));
            // ---- the sample lane: interpolated 12-bit codes ---------------------------------------------------------------------------
            const uint32_t base = uint32_t(r.y(0x14)) & 0xffffff;
            const int32_t fold = r.y(0x21);
            int32_t laneY[dpro::lane];
            const auto audio = [&](const uint32_t address) { return t.audio->y(address); };
            for(size_t i = 0; i < dpro::lane; ++i)
            {
                int64_t position = fromWord(phaseX[2 * i]);
                const bool odd = (hiBits(position) & 1u) != 0;
                position = dpro::lsrHigh(position, 1);
                const uint32_t n0 = uint32_t(limitWord(position)) & 0xffffff;
                position = wrap56(position + (int64_t(odd ? 1 : 0) << 24));
                if(swave::geAcc(position, fromWord(fold))) position = wrap56(position - fromWord(0x100));
                const uint32_t n3 = uint32_t(limitWord(position)) & 0xffffff;
                laneY[i] = limitWord(dpro::interpolate(audio, base, n0, n3, odd, phaseX[2 * i + 1]));
            }
            // ---- the decimating filter ---------------------------------------------------------------------------------------------------
            DecimatorState state{{r.y(0x28), r.y(0x29), r.y(0x2a), r.y(0x2b), r.y(0x2c)}};
            if(floatPath) dpro::decimateFloat(*t.filter, &r.fs[0], state, laneY, 5, out, kOutputLevel); else dpro::decimate(*t.filter, state, laneY, 5, out);
            r.y(0x28) = state.w[0]; r.y(0x29) = state.w[1]; r.y(0x2a) = state.w[2]; r.y(0x2b) = state.w[3]; r.y(0x2c) = state.w[4];
        }
    };
}
