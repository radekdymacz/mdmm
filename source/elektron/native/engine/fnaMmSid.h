#pragma once
// Monomachine SID-6581 (machine id 3, docs/MACHINES.md (SID-6581 (Monomachine) machine DSP review)): two phase accumulators (the second one hard-synchronised or
// ring-multiplied to the first), five wave shapers chosen by the wave word, a 12x decimating half-band filter.
// Recovered from the Monomachine OS 1.32B voice routine in the DSP56300 interpreter, written independently.
//
// Block structure (one call = 16 output frames = 32 words, left and right written alike):
//   1. the dispatcher's phase increment (a 56-bit accumulator) is scaled into the first oscillator's increment, written to record
//      word +0x16; the second increment comes from the neighbour track's pitch (word -1) or from the detune word +0xa;
//   2. both oscillators run 192 steps (12 per output frame) into two scratch lanes (X: phase of one, Y: phase of the other);
//      sync mode (word +8 >= 0.5) resets the second oscillator whenever the first wraps;
//   3. the wave word (+7) picks one of five shapers that turn the lanes into 192 samples: triangle, raw saw, pulse, the measured
//      combined-wave table, sampled noise. Bit 21 of word +8 replaces the shaper by a ring product;
//   4. a 192-in 16-out decimating half-band filter (state in words +0x1b..+0x1f) produces the 16 frames.
// All arithmetic is the integer arithmetic of the original (fnaMmDsp.h); the instruction order of every loop is kept because the
// original software-pipelines its loads, so which sample pairs with which is part of the behaviour.
#include "fnaMmDecimator.h"
#include "fnaMmDsp.h"
#include "fnaMmTables.h"
#include "fnaMmVoice.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmSidFilter.h"
#include "romTables/mmSidWave.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>

namespace fna::mm
{
    // The combined-wave table: 4096 entries by the top 12 bits of a phase word. Original = measured words of the machine
    // (engine/romTables/mmSidWave.h); Fna = the product's analytic stand-in (docs/MACHINES.md (SID-6581 (Monomachine) machine DSP review)).
    class SidWaveTable
    {
    public:
        static constexpr size_t kSize = 4096;
        explicit SidWaveTable(TableSource _source = TableSource::Original)
        {
            for(size_t i = 0; i < kSize; ++i)
                m_words[i] = _source == TableSource::Original ? fna::romTables::mmSidWave[i] : fnaWord(i);
        }
        int32_t operator[](size_t _i) const { return m_words[_i & (kSize - 1)]; }
        // Stand-in: the table's clean component. Above the half-way index the measured table follows an 8-bit descending sawtooth
        // of the index (the top bit set below index 3072); the analog dropouts of the real combined waveforms (neighbouring bits
        // pulling each other down) and the small hump below index 1024 are not modelled. Equal to the measured word at 1688 of 4096
        // indices (1603 of the 2048 above the half-way index), correlation 0.23, rms difference 1.5 times the table's own rms (docs/MACHINES.md (SID-6581 (Monomachine) machine DSP review)).
        static int32_t fnaWord(size_t _i)
        {
            if(_i < 2048) return 0;
            const int k = int((_i >> 3) & 0x7f);
            int v = (~k) & 0x7f;
            if(((_i >> 10) & 1) == 0) v |= 0x80;
            return int32_t((v >= 128 ? v - 256 : v) * 65536);
        }
    private:
        std::array<int32_t, kSize> m_words{};
    };

    // The decimating output filter of the machine (twelve lane samples in, one frame out; docs/MACHINES.md (SID-6581 (Monomachine) machine DSP review)), from either source:
    //   Original: ten section coefficients and the input gain of the machine (engine/romTables/mmSidFilter.h), run by the shared decimator.
    //   Fna:      a designed filter, the product's own: a fifth-order Chebyshev low-pass (2 dB passband ripple, passband edge 0.0255 of the lane
    //             rate = 13.5 kHz at the output rate, bilinear transform, a biquad pair and a first-order section) run at the lane rate,
    //             every twelfth sample kept, scaled to the original filter's DC gain (0.190446). Against the original's response (an equiripple
    //             filter of about 3 dB ripple with an 80 dB stopband; measured with sines through both, engine/fnaRomAlternativesTest.cpp): the
    //             passband agrees within 2 dB, the transition within 6 dB, the stopband is 50 to 60 dB down instead of 80; the original's
    //             section structure is not reproduced. The five state words of the record hold the sections' states as float bit patterns.
    class SidFilterTable
    {
    public:
        struct Iir
        {
            struct Biquad { double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
            Biquad section[2];
            double firstB0 = 0, firstB1 = 0, firstA1 = 0;
        };
        explicit SidFilterTable(TableSource _source = TableSource::Original) : m_original(_source == TableSource::Original)
        {
            for(size_t i = 0; i < m_words.size(); ++i) m_words[i] = m_original ? fna::romTables::mmSidFilter[i] : 0;
            if(!m_original) design();
        }
        [[nodiscard]] bool original() const { return m_original; }
        [[nodiscard]] int32_t coefficient(const size_t _i) const { return m_words[_i]; }
        [[nodiscard]] const int32_t* coefficients() const { return m_words.data(); }
        [[nodiscard]] int32_t inputGain() const { return m_words[10]; }
        [[nodiscard]] const Iir& iir() const { return m_iir; }
        // DC gain of the original filter (0.190446): the designed filter's gain at DC.
        static constexpr double kDcGain = 0.190446;
    private:
        // Fifth-order Chebyshev type I: poles from the analytic prototype, bilinear transform with prewarping, zeros at z = -1, unity DC gain per
        // section, then the overall DC gain.
        void design()
        {
            constexpr double pi = 3.14159265358979323846, rippleDb = 2.0, edge = 0.0255;
            constexpr int order = 5;
            const double epsilon = std::sqrt(std::pow(10.0, rippleDb / 10.0) - 1.0);
            const double mu = std::asinh(1.0 / epsilon) / order;
            const double warp = std::tan(pi * edge);
            // analogue poles (normalised to the passband edge), one conjugate pair per biquad and the real pole
            const auto bilinear = [&](const std::complex<double> s) { const std::complex<double> w = s * warp; return (1.0 + w) / (1.0 - w); };
            for(int k = 1; k <= 2; ++k)
            {
                const double theta = (2 * k - 1) * pi / (2.0 * order);
                const std::complex<double> p = bilinear({-std::sinh(mu) * std::sin(theta), std::cosh(mu) * std::cos(theta)});
                Iir::Biquad& q = m_iir.section[k - 1];
                q.a1 = -2.0 * p.real(); q.a2 = std::norm(p);
                const double dc = (1.0 + q.a1 + q.a2) / 4.0;   // zeros (1 + z^-1)^2 at DC give 4
                q.b0 = dc; q.b1 = 2.0 * dc; q.b2 = dc;
            }
            const std::complex<double> real = bilinear({-std::sinh(mu), 0.0});
            m_iir.firstA1 = -real.real();
            const double dc = (1.0 + m_iir.firstA1) / 2.0;
            m_iir.firstB0 = dc * kDcGain; m_iir.firstB1 = dc * kDcGain;
        }
        std::array<int32_t, 11> m_words{};
        Iir m_iir{};
        bool m_original;
    };

    struct SidTables
    {
        const PitchIncrementTable* increment = nullptr;
        const SidWaveTable* wave = nullptr;
        const SidFilterTable* filter = nullptr;
    };

    struct Sid6581
    {
        // Record words (offsets from the track record):
        //   y +4  tune of the second oscillator (added twice to the pulse width)      y +5  pulse width sweep rate
        //   y +6  trigger option: >= 0.5 clears the pulse width phase at a trigger     y +7  wave select (fifths)
        //   y +8  >= 0.5 hard sync; bit 21 ring product                                y +9  >= 0.5 second pitch from the neighbour track
        //   y +0xa second oscillator interval                                          x/y -1 neighbour track pitch
        //   +0x16 first increment, +0x17 / +0x18 phases, +0x19 pulse width phase, +0x1a noise register, +0x1b..+0x1f filter state,
        //   +0x22 last noise lane phase, +0x23 held noise, +0x24 second noise register.
        static constexpr int kIncrement = 0x16, kPhaseA = 0x17, kPhaseB = 0x18, kWidthPhase = 0x19, kNoiseA = 0x1a;
        static constexpr int kFilter = 0x1b, kNoisePhase = 0x22, kNoiseHeld = 0x23, kNoiseB = 0x24;

        static void init(Record& r)
        {
            r.y(kWidthPhase) = 0;
            for(int o = kFilter; o <= 0x1f; ++o) r.y(o) = 0;
            r.y(kNoiseA) = 0x19b5;
        }
        static void trigger(Record& r)
        {
            if(r.y(6) >= 0x400000) r.y(kWidthPhase) = 0;
        }

        static constexpr size_t lane = 192;                // samples per block (12 per output frame)

        // The original's logical shift right of the accumulator's high word (bits 47:24 only).
        static int64_t lsrHigh(const int64_t a, const int n) { return withHiWord(a, hiBits(a) >> n); }

        // The block's two increments (control rate, once per block; shared by the float voice, fnaMmSidFloat.h): `first` is written to y(+0x16),
        // `second` drives the other oscillator.
        static void increments(Record& r, const int64_t inc, const SidTables& t, int32_t& first, int32_t& second)
        {
            // ---- first increment: y(+0x16) --------------------------------------------------------------------------
            int64_t a = asr(inc, 15);
            uint32_t xu = a0(a);
            a = wrap56(a + mulUU(xu, 0xfd9fb3));
            a = lsrHigh(a, 5);
            int32_t x0 = limitWord(a);
            a = asl(a, 4);
            if(fromWord(r.y(7)) < fromWord(0x666666)) a = fromWord(x0);
            r.y(kIncrement) = limitWord(a);
            x0 = limitWord(a);
            // ---- second increment -----------------------------------------------------------------------------------
            int64_t b = fromWord(r.y(0xa));
            b = asr(b, 6);
            b = addWord(b, 0x400);
            int32_t y0 = limitWord(b);
            if(r.y(9) >= 0x400000)
            {
                a = fromWord(r.x(-1));
                if(a == 0) a = fromWord(r.y(-1));
            }
            else
            {
                a = mulSS(0x2000, r.y(0xa));
                a = addWord(a, 0x800);
            }
            b = asr(a, 11);
            a = andHigh(a, 0x7ff);
            const int32_t index = limitWord(a);
            x0 = limitWord(b);
            a = fromWord((*t.increment)[size_t(index) & 0x7ff]);
            a = asr(a, 10);
            a = asl(a, x0 & 0x3f);
            x0 = limitWord(a);
            a = mulSS(0x20b40, x0);
            a = asr(a, 18);
            xu = a0(a);
            a = mulUU(xu, 0xfd9fb3);
            a = lsrHigh(a, 2);
            y0 = limitWord(a);
            first = r.y(kIncrement);
            second = y0;
        }

        static void render(Record& r, const int64_t inc, const SidTables& t, int32_t* const out)
        {
            int32_t x0 = 0, y0 = 0;
            increments(r, inc, t, x0, y0);

            // ---- the two phase lanes ---------------------------------------------------------------------------------
            int32_t laneX[lane], laneY[lane];
            int64_t a = 0;
            int64_t b = 0;
            a = withA1(a, r.y(kPhaseA));
            b = withA1(b, r.y(kPhaseB));
            if(r.y(8) >= 0x400000)
            {
                // hard sync: the lane-Y oscillator advances by the first increment; when it wraps the lane-X oscillator restarts
                b = addWord(b, x0);
                a = addWord(a, y0);
                bool carry = ((b >> 48) & 1) != 0; b &= ~(int64_t(1) << 48); if(carry) a = 0;
                for(size_t k = 0; k < lane - 1; ++k)
                {
                    laneY[k] = a1(b);
                    b = addWord(b, x0);
                    laneX[k] = a1(a);
                    a = addWord(a, y0);
                    carry = ((b >> 48) & 1) != 0; b &= ~(int64_t(1) << 48); if(carry) a = 0;
                }
                laneY[lane - 1] = a1(b);
                laneX[lane - 1] = a1(a);
            }
            else
            {
                for(size_t k = 0; k < lane; ++k)
                {
                    laneY[k] = a1(b);
                    b = addWord(b, y0);
                    laneX[k] = a1(a);
                    a = addWord(a, x0);
                }
            }
            r.y(kPhaseB) = a1(b);
            r.y(kPhaseA) = a1(a);

            // ---- shaper: lanes -> 192 samples in lane Y -------------------------------------------------------------
            const int32_t waveWord = r.y(8);
            if((waveWord & 0x200000) != 0) ring(laneX, laneY);
            else
            {
                const int64_t w = fromWord(r.y(7));
                if(u56(w) < u56(fromWord(0x199999))) triangle(laneX, laneY);
                else if(u56(w) < u56(fromWord(0x333333))) copy(laneX, laneY);
                else if(u56(w) < u56(fromWord(0x4ccccc))) pulse(r, laneX, laneY);
                else if(u56(w) < u56(fromWord(0x666666))) combined(*t.wave, laneX, laneY);
                else noise(r, laneX, laneY);
            }
            decimate(r, laneY, *t.filter, out);
        }

        // The shapers (public: the float voice runs the noise registers through the same integer code).
        // 146493: |Y x X| with the original's load pipeline (the Y operand lags the X operand).
        static void ring(const int32_t* const X, int32_t* const Y)
        {
            size_t r0 = 0, r4 = 0;
            int32_t x0 = X[r0++], y0 = Y[r4];
            int64_t b = roundAcc(mulSS(y0, x0)), a;
            x0 = X[r0++]; y0 = Y[r4];
            b = abs56(b);
            for(int i = 0; i < 95; ++i)
            {
                a = roundAcc(mulSS(y0, x0));
                x0 = X[(r0++) % lane]; y0 = Y[r4];
                Y[r4++] = limitWord(b); a = abs56(a);
                b = roundAcc(mulSS(y0, x0));
                x0 = X[(r0++) % lane]; y0 = Y[r4];
                Y[r4++] = limitWord(a); b = abs56(b);
            }
            a = roundAcc(mulSS(y0, x0));
            Y[r4++] = limitWord(b); a = abs56(a);
            Y[r4++] = limitWord(a);
        }
        // 14647d: 2 (|x| - 0.5)
        static void triangle(const int32_t* const X, int32_t* const Y)
        {
            for(size_t i = 0; i < lane; ++i)
            {
                int64_t a = abs56(fromWord(X[i]));
                a = wrap56(a - fromWord(0x400000));
                a = asl(a, 1);
                Y[i] = limitWord(a);
            }
        }
        // 146474: the raw phase
        static void copy(const int32_t* const X, int32_t* const Y)
        {
            for(size_t i = 0; i < lane; ++i) Y[i] = X[i];
        }
        // 1464a1: (x - width) * 128, saturated; the width sweeps by word +5 and is offset by twice word +4
        static void pulse(Record& r, const int32_t* const X, int32_t* const Y)
        {
            int64_t a = asr(fromWord(r.y(5)), 9);
            a = addWord(a, r.y(kWidthPhase));
            r.y(kWidthPhase) = a1(a);
            a = addWord(a, r.y(4));
            a = addWord(a, r.y(4));
            int64_t b = fromWord(a1(a));
            b = abs56(b);
            const int32_t width = limitWord(b);
            for(size_t i = 0; i < lane; ++i)
            {
                int64_t v = wrap56(fromWord(X[i]) - fromWord(width));
                v = asl(v, 7);
                Y[i] = limitWord(v);
            }
        }
        // 1464de: the measured combined-wave table read by the top 12 bits of every second phase; the table word read one pair behind is
        // written twice, alternately for the two phase streams (the original's pipelined loads are kept)
        static void combined(const SidWaveTable& T, const int32_t* const X, int32_t* const Y)
        {
            size_t r0 = 0, r4 = 0;
            auto next = [&]() { const int32_t w = X[r0]; r0 = (r0 + 2) % lane; return (uint32_t(w) & 0xffffff) >> 12; };
            uint32_t n1 = next();
            uint32_t n5 = next();
            int32_t x0 = T[n1], y0 = T[n5];
            Y[r4++] = x0; Y[r4++] = x0;
            for(int i = 0; i < 47; ++i)
            {
                Y[r4++] = y0; Y[r4++] = y0;
                const uint32_t na = next();
                const uint32_t nb = next();
                x0 = T[n1]; n1 = na;
                y0 = T[n5]; n5 = nb;
                Y[r4++] = x0; Y[r4++] = x0;
            }
            Y[r4++] = y0; Y[r4++] = y0;
        }
        // 1464c0: two noise registers (rotate left, exclusive-or the feedback word on carry) feed every fourth sample of lane Y;
        // lane X's wraps (the phase difference going negative) take the held value
        static void noise(Record& r, const int32_t* const X, int32_t* const Y)
        {
            int64_t a = fromWord(r.y(kNoiseA)), b = fromWord(r.y(kNoiseB));
            size_t r4 = 0;
            constexpr int32_t feedback = 0x658100;
            // The carry flag between iterations: rol shifts the old carry into bit 24 of the next rotate.
            bool c = false;
            auto rotate = [&](int64_t& acc)
            {
                const uint32_t w = hiBits(acc);
                const bool outBit = (w & 0x800000) != 0;
                const uint32_t n = ((w << 1) | (c ? 1u : 0u)) & 0xffffff;
                acc = withHiWord(acc, n);
                c = outBit;
                if(c) acc = withHiWord(acc, hiBits(acc) ^ uint32_t(feedback));
            };
            for(int i = 0; i < 48; ++i)
            {
                Y[r4] = a1(a); r4 = (r4 + 4) % lane;
                rotate(a);
                Y[r4] = a1(b); r4 = (r4 + 4) % lane;
                rotate(b);
            }
            r.y(kNoiseA) = a1(a);
            r.y(kNoiseB) = a1(b);
            int32_t x0 = r.y(kNoisePhase);
            b = fromWord(r.y(kNoiseHeld));
            r4 = 0;
            for(size_t k = 0; k < 48; ++k)
            {
                const int32_t y0 = Y[r4];
                int64_t acc = fromWord(X[(4 * k) % lane]);
                const int64_t diff = wrap56(acc - fromWord(x0));
                x0 = limitWord(acc);
                if(diff < 0) b = fromWord(y0);
                for(int j = 0; j < 4; ++j) Y[r4++] = limitWord(b);
            }
            r.y(kNoisePhase) = x0;
            r.y(kNoiseHeld) = limitWord(b);
        }

    public:
        // 192 samples in, 16 frames out: the shared decimator (fnaMmDecimator.h) with the SID constants, or the designed filter (public for the
        // response measurement of engine/fnaRomAlternativesTest.cpp)
        static void decimate(Record& r, const int32_t* const Y, const SidFilterTable& F, int32_t* const out)
        {
            if(!F.original())
            {
                // designed filter (SidFilterTable): the chebyshev sections at the lane rate, every twelfth sample is a frame
                const auto& f = F.iir();
                float s[5];
                for(size_t i = 0; i < 5; ++i) std::memcpy(&s[i], &r.y(kFilter + int(i)), sizeof(float));   // state words hold float bit patterns (0 = cleared)
                double z1[2] = {s[0], s[2]}, z2[2] = {s[1], s[3]}, z3 = s[4];
                for(size_t i = 0; i < lane; ++i)
                {
                    double v = double(Y[i]);
                    for(int k = 0; k < 2; ++k)   // transposed direct form II
                    {
                        const auto& q = f.section[k];
                        const double o = q.b0 * v + z1[k];
                        z1[k] = q.b1 * v - q.a1 * o + z2[k];
                        z2[k] = q.b2 * v - q.a2 * o;
                        v = o;
                    }
                    const double o = f.firstB0 * v + z3;
                    z3 = f.firstB1 * v - f.firstA1 * o;
                    if(i % 12 == 11)
                    {
                        const int32_t word = int32_t(std::clamp<long long>(std::llround(o), -8388608LL, 8388607LL));
                        out[2 * (i / 12)] = word; out[2 * (i / 12) + 1] = word;
                    }
                }
                s[0] = float(z1[0]); s[1] = float(z2[0]); s[2] = float(z1[1]); s[3] = float(z2[1]); s[4] = float(z3);
                for(size_t i = 0; i < 5; ++i) std::memcpy(&r.y(kFilter + int(i)), &s[i], sizeof(float));
                return;
            }
            DecimatorState state;
            for(size_t i = 0; i < 5; ++i) state.w[i] = r.y(kFilter + int(i));
            runDecimator(state, F.coefficients(), F.inputGain(), DecimatorSpec{10, 6, 16}, Y, lane, out);
            for(size_t i = 0; i < 5; ++i) r.y(kFilter + int(i)) = state.w[i];
        }
    };
}
