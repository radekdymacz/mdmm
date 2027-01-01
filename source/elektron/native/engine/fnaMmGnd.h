#pragma once
// Monomachine GND family: GND-GND (id 0, silent), GND-SIN (id 1, interpolated sine oscillator), GND-NOIS (id 2, filtered noise).
// Recovered from the Monomachine OS 1.32B DSP routines in the DSP56300 interpreter, written independently.
// Each machine is three static functions over the voice record (fnaMmVoice.h): init (machine change), trigger, render.
// Render receives the phase increment `inc` from the pitch stage and fills 32 output words (signed 24-bit).
#include "fnaMmDsp.h"
#include "fnaMmSineTable.h"
#include "fnaMmVoice.h"
#include "fnaRomAlternatives.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmNoiseTaps.h"
#include <array>
#include <cstdint>

namespace fna::mm
{
    // GND-GND: no state, 32 zero words.
    struct GndGnd
    {
        static void init(Record&) {}
        static void trigger(Record&) {}
        static void render(Record&, int64_t, const SineTable&, int32_t* _out) { for(int i = 0; i < 32; ++i) _out[i] = 0; }
    };

    // GND-SIN: a table oscillator. The increment (48-bit, from the pitch stage) is scaled by 0x17c6f9 and smoothed by a
    // linear ramp across the block (one sixteenth of the change per step). 16 phase positions per block (integer table
    // address + 24-bit fraction) are read with linear interpolation; every value is written twice, so the machine runs at
    // half the block rate. Output amplitude is a quarter of the table.
    struct GndSin
    {
        static constexpr int kBaseAddress = 0x14a000; // table address of cycle index 0 (the state keeps the address form)
        static void init(Record& r)
        {
            r.x(0x10) = kBaseAddress;
            r.y(0x10) = 0;
        }
        static void trigger(Record&) {}
        static void render(Record& r, int64_t _inc, const SineTable& _sine, int32_t* _out)
        {
            constexpr int32_t kScale = 0x17c6f9;
            int64_t scaled = mulSU(kScale, loWord(_inc));
            scaled = wrap56((scaled >> 24) + mulSS(kScale, hiWord(_inc)));
            const int64_t previous = fromPair(r.x(0x12), uint32_t(r.y(0x12)) & 0xffffff);
            r.x(0x12) = hiWord(scaled);
            r.y(0x12) = sext24(loWord(scaled));
            const int64_t stepFull = asr(wrap56(scaled - previous), 4);
            const int64_t step = fromPair(hiWord(stepFull), loWord(stepFull)); // y1:y0
            int64_t ramp = previous;
            // phase accumulator b: b1 = table address, b0 = fraction (b2 keeps whatever the additions carried into it)
            int64_t phase = fromPair(r.x(0x10), uint32_t(r.y(0x10)) & 0xffffff);
            uint32_t posHi[16], posLo[16];
            for(int i = 0; i < 16; ++i)
            {
                ramp = wrap56(ramp + step);
                const int64_t stored = limitPair(phase); // the position store saturates when b2 is not a sign extension
                posHi[i] = uint32_t(hiWord(stored)) & 0xffffff;
                posLo[i] = loWord(stored);
                phase = wrap56(phase + ramp);
                // keep the address inside the 8192-word table: b1 &= 0x1fff, then + base (b2 and b0 untouched)
                const uint64_t bits = uint64_t(phase);
                const uint64_t masked = (bits & ~(uint64_t(0xffffff) << 24)) | (uint64_t((bits >> 24) & 0x1fff) << 24);
                phase = addWord(wrap56(int64_t(masked << 8) >> 8), kBaseAddress);
            }
            r.x(0x10) = hiWord(phase);
            r.y(0x10) = sext24(loWord(phase));
            for(int i = 0; i < 16; ++i)
            {
                const uint32_t index = posHi[i] & 0x1fff;
                const int32_t t0 = _sine.at(index);
                const int32_t t1 = _sine.at((index + 1) & 0x1fff);
                int64_t a = mulSU(-t0, posLo[i]);
                a = addWord(a, t0);
                a = addWord(a, t0);
                a = wrap56(a + mulSU(t1, posLo[i]));
                a = asr(asr(a, 1), 2);
                const int32_t v = limitWord(a);
                _out[2 * i] = v;
                _out[2 * i + 1] = v;
            }
        }
    };

    // GND-NOIS: a Fibonacci noise generator feeding a half-rate filter pair (two interleaved chains, even and odd samples),
    // two leaky integrators, a three-way mix of raw / filtered / integrated noise (weights from word +5) and a final
    // sum-and-difference stage (words +4 and +6). The two filter chains share seven taps: a 4-tap forward window on the
    // noise and a 3-tap recursive part on the chain's own past output. All state is kept in the record (+0x10..+0x18).
    struct GndNois
    {
        static void init(Record& r)
        {
            r.y(0x10) = 0x0a; // generator pair (older, newer) at machine change
            r.y(0x11) = 1;
        }
        static void trigger(Record&) {}
        // The seven filter taps: four forward and three recursive weights, from either source (docs/ROM-TABLES.md): the original words or the
        // independent alternative (the published third-order pink-noise filter, fnaRomAlternatives.h).
        using Taps = std::array<int32_t, 7>;
        static Taps taps(const TableSource source)
        {
            Taps t{};
            if(effectiveTableSource(source) == TableSource::Original) { for(size_t i = 0; i < 7; ++i) t[i] = fna::romTables::mmNoiseTaps[i]; }
            else { fna::romAlt::MmNoiseTapsWords alt; alt.generate(); t = alt.words; }
            return t;
        }
        static void render(Record& r, int64_t inc, const SineTable& sine, int32_t* _out)
        {
            static const Taps standard = taps(defaultTableSource());   // for callers without a context (gates, tests)
            render(r, inc, sine, standard, _out);
        }
        static void render(Record& r, int64_t, const SineTable&, const Taps& tap, int32_t* _out)
        {
            r.x(-0x19) = 0;
            // scratch lanes: X[0..5] filter input history, X[6..37] noise, Z (= lane at 0x26) filter output history and output
            int32_t lane[0xa0] = {};
            // 1. noise: x(n) = x(n-1) + x(n-2) modulo 2^24, 32 words
            int32_t older = r.y(0x10), newer = r.y(0x11);
            for(int i = 0; i < 16; ++i)
            {
                const int32_t first = wrap24(int64_t(older) + newer);
                const int32_t second = wrap24(int64_t(newer) + first);
                lane[6 + 2 * i] = first;
                lane[7 + 2 * i] = second;
                older = first;
                newer = second;
            }
            // the stored pair is (newest, second newest): the next block starts from (older, newer) = (newest, previous)
            r.y(0x10) = newer;
            r.y(0x11) = older;
            // 2. filter chains
            lane[0] = r.x(0x14); lane[1] = r.y(0x14);
            lane[2] = r.x(0x13); lane[3] = r.y(0x13);
            lane[4] = r.x(0x12); lane[4 + 1] = r.y(0x12);
            int32_t* const z = lane + 0x26;
            z[0] = r.x(0x17); z[1] = r.y(0x17);
            z[2] = r.x(0x16); z[3] = r.y(0x16);
            z[4] = r.x(0x15); z[5] = r.y(0x15);
            for(int k = 0; k < 16; ++k)
            {
                for(int chain = 0; chain < 2; ++chain)
                {
                    const int j = 2 * k + chain;
                    int64_t acc = mulSS(lane[j], tap[0]);
                    acc = wrap56(acc + mulSS(lane[j + 2], tap[1]));
                    acc = wrap56(acc + mulSS(lane[j + 4], tap[2]));
                    acc = wrap56(acc + mulSS(lane[j + 6], tap[3]));
                    acc = wrap56(acc + mulSS(z[j], tap[4]));
                    acc = wrap56(acc + mulSS(z[j + 2], tap[5]));
                    acc = wrap56(acc + mulSS(z[j + 4], tap[6]));
                    z[6 + j] = limitWord(asl(acc, 2));
                }
            }
            r.x(0x14) = lane[32]; r.y(0x14) = lane[33];
            r.x(0x13) = lane[34]; r.y(0x13) = lane[35];
            r.x(0x12) = lane[36]; r.y(0x12) = lane[37];
            r.x(0x17) = lane[0x46]; r.y(0x17) = lane[0x47];
            r.x(0x16) = lane[0x48]; r.y(0x16) = lane[0x49];
            r.x(0x15) = lane[0x4a]; r.y(0x15) = lane[0x4b];
            // 3. two leaky integrators on the even / odd noise; the pre-update value is the lane output
            int64_t ia = fromWord(r.x(0x18)), ib = fromWord(r.y(0x18));
            constexpr int32_t kIn = 0x020000, kLeak = -0x347;
            int32_t* const integ = lane + 0x4c;
            for(int k = 0; k < 16; ++k)
            {
                const int32_t na = limitWord(ia);
                integ[2 * k] = na;
                ia = wrap56(ia + mulSS(kIn, lane[6 + 2 * k]));
                ia = wrap56(ia + mulSS(kLeak, na));
                const int32_t nb = limitWord(ib);
                integ[2 * k + 1] = nb;
                ib = wrap56(ib + mulSS(kIn, lane[7 + 2 * k]));
                ib = wrap56(ib + mulSS(kLeak, nb));
            }
            r.x(0x18) = limitWord(ia);
            r.y(0x18) = limitWord(ib);
            // 4. mix weights from word +5: raw (wRaw), filtered (wFilt), integrated (wInt)
            const int64_t full = fromWord(0x7fffff);
            int32_t wRaw, wFilt, wInt;
            int64_t twice = wrap56(full - fromWord(r.y(5)));
            twice = wrap56(twice - fromWord(r.y(5)));
            if(twice >= 0)
            {
                wRaw = limitWord(asr(twice, 2));
                wFilt = limitWord(asl(fromWord(r.y(5)), 1));
                wInt = 0;
            }
            else
            {
                const int64_t over = asl(wrap56(fromWord(r.y(5)) - fromWord(0x400000)), 1);
                wRaw = 0;
                wInt = limitWord(over);
                wFilt = limitWord(wrap56(full - over));
            }
            for(int k = 0; k < 16; ++k)
            {
                for(int chain = 0; chain < 2; ++chain)
                {
                    const int j = 2 * k + chain;
                    int64_t acc = mulSS(wRaw, lane[6 + j]);
                    acc = wrap56(acc + mulSS(wFilt, lane[0x2c + j]));
                    acc = wrap56(acc + mulSS(wInt, lane[0x4c + j]));
                    lane[0x80 + j] = limitWord(acc);
                }
            }
            // 5. final stage: word +4 skews the pair, word +6 chooses a swapped (>= 0.5) or duplicated pair
            const int64_t half = fromWord(0x400000);
            const int32_t wp = limitWord(wrap56(half + mulSS(r.y(4), 0x400000)));
            const int32_t wm = limitWord(wrap56(half + mulSS(-r.y(4), 0x400000)));
            const bool swapped = fromWord(r.y(6)) >= half;
            for(int k = 0; k < 16; ++k)
            {
                const int32_t m0 = lane[0x80 + 2 * k], m1 = lane[0x81 + 2 * k];
                int64_t a = wrap56(mulSS(wp, m0) + mulSS(wm, m1));
                int64_t b = swapped ? wrap56(mulSS(m0, wm) + mulSS(m1, wp)) : wrap56(mulSS(wp, m0) + mulSS(wm, m1));
                _out[2 * k] = limitWord(a);
                _out[2 * k + 1] = limitWord(b);
            }
        }
    };
}
