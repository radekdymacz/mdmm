#pragma once

// Independent alternatives of the Monomachine ROM-derived tables (docs/ROM-TABLES.md, "Alternatives to the original tables").
//
// Every generator here is a closed form, a designed filter or a fitted law written from the structure of the table, with a handful of
// numbers that were FITTED to the original words (fitted, not copied: scripts/fna-rom-alt-fit.py reads the original headers once to find
// them and prints the error of every family; engine/fnaRomAlternativesTest.cpp pins the error bounds against the compiled-in originals).
// No original word is stored here. All generation happens off the audio thread (control thread, at prepare time).
//
// Families (error against the original over the whole domain, words of 24 bits):
//   mmEnvAttack / mmEnvFall   geometric ramps A exp(-r i)                    at most 5 / 4 words, relative 4e-3 at the tail
//   mmEnvDecay                -2^23 exp(-exp(a + b i))                        all 128 words equal
//   mmDelayRom                time units and tempo divisors: closed forms     within one word; the two filter curves are
//                             1 - exp(-F(x)), one shared soft-limit shape F  within 240 words each (0.003 % of full scale)
//   mmFilterRom               angle grid W0 2^(i / 128): cos, sin, tan(w / 2), exp(-m w); gain curves A^i and their sums;
//                             the logarithm table; two fitted rational curves and the distortion shaper (see generate())
//   mmSwave*                  detune ratios 2^22 (1 +- i / 4096)^(+-1) (exact), the filter ROM curves, a Blackman-windowed sinc
//   mmReverbRom               diffuser gains exp(-k L), comb decay 2^-1/2 10^(-3 d / (fs T)), damping (1 - s)^d: closed forms of the comb delays d   within 28 words (diffusers), one (decay), exact (damping)
//   mmNoiseTaps               the published third-order pink-noise filter, one fitted gain (all seven words equal within a word)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna::romAlt
{
    inline constexpr double word23 = 8388608.0;   // 2^23

    namespace detail
    {
        // Nearest integer, halves up (the sign never matters at a half boundary for these tables).
        inline int32_t nearest(const double value) { return int32_t(std::floor(value + 0.5)); }
        inline int32_t clipPositive(const int32_t v) { return v > 8388607 ? 8388607 : v; }

        // The soft-limited one-pole exponent shared by three curves (the delay ROM's two filter-coefficient curves and the filter ROM's one-pole curve):
        // c = 1 - exp(-F(x)) with x proportional to the cutoff angle. F(x) = x (1 + a x^2 + b x^4) / sqrt(1 + c x^2 + d x^4 + e x^6) is odd, equals x for
        // small x, bends over from about x = 0.5 and peaks at 2.451 (x = 5, beyond every x the tables reach: the argument is clamped to 4.9). Its five shape
        // constants were fitted jointly to the three curves (docs/ROM-TABLES.md); the scale of x is a separate fitted number per curve.
        inline double softLimit(double x)
        {
            constexpr double a = 0.09309447391588069, b = -0.0007685636203555241, c = 0.3036185686513457, d = 0.026058514274815127, e = 0.0005662817210066695;
            x = x > 4.9 ? 4.9 : x;
            const double x2 = x * x, x4 = x2 * x2;
            return x * (1.0 + a * x2 + b * x4) / std::sqrt(1.0 + c * x2 + d * x4 + e * x4 * x2);
        }
        inline int32_t onePole(const double x) { return clipPositive(nearest(8388608.0 * (1.0 - std::exp(-softLimit(x))))); }
    }

    // ---- envelopes (Y:$141800, $141880, $141a00; docs/MACHINES.md (MM envelopes (review record))) --------------------------------------------------------------------
    struct MmEnvelopeWords
    {
        static constexpr size_t count = 128;
        std::array<int32_t, count> attack{}, decay{}, fall{};

        // Attack increment per block: 2^22 exp(-0.0835485 i)   (fitted rate; at most 5 words off, 2.5 rms).
        // Decay multiplier (negative):  -2^23 exp(-exp(-2.226238 - 0.0673029 i)), the last entry -2^23 (hold)   (all 128 equal).
        // Filter-envelope decrement:    2^17 exp(-0.0564727 i), the last entry 0                               (at most 4 words off).
        // The decay multiplier of index i (also the FM+-DYN decay factors, which are the same words).
        static int32_t decayWord(const size_t i)
        {
            constexpr double a = -2.2262383945931887, b = -0.06730291171978248;
            return i + 1 >= count ? -8388608 : -detail::nearest(word23 * std::exp(-std::exp(a + b * double(i))));
        }
        void generate()
        {
            constexpr double attackRate = -0.08354851603295603, fallRate = -0.05647266006543322;
            for(size_t i = 0; i < count; ++i)
            {
                attack[i] = detail::nearest(4194304.0 * std::exp(attackRate * double(i)));
                decay[i] = decayWord(i);
                fall[i] = i + 1 == count ? 0 : detail::nearest(131072.0 * std::exp(fallRate * double(i)));
            }
        }
    };

    // ---- the FX-REVERB data (X:$14561c..$145931, 790 words; docs/MACHINES.md (Monomachine FX machines and the bus model (review record))) -------------------------------------------------------------
    // The block holds five all-pass coefficients, the ring moduli of the five diffusers and the six combs (lengths of the design: the model's own constants), and
    // two tables of 64 rows of six words, one row picked by DEC and one by DAMP. All three families are closed forms of the delay each comb line really has (the
    // distance from its read to its write pointer, d = 2663, 2447, 1811, 1621, 1399 and 613 words):
    //   [0, 5)       diffuser coefficients      (-1)^(j+1) 2^23 exp(-k L)   with k = 8.003264e-4 per word of the ring length L = 47, 67, 101, 149, 223   (within 28 words)
    //   [5, 16)      ring moduli                46, 66, 100, 148, 222 and 2678, 2462, 1826, 1636, 2047, 1023 (lengths minus one)                          (all equal)
    //   [16, 400)    comb gains by DEC row r    2^23 2^-1/2 10^(-3 d / (44100 T_r)),  T_r = 0.4 s 10^(r / 63): a reverb time from 0.4 to 4 s              (within one word, 2 of 384 differ)
    //   [400, 406)   zeros: the damping row while the fade-in runs                                                                                    (all equal)
    //   [406, 790)   damping by DAMP row r      2^23 (1 - s_r)^d,  s_r = (1 + 25e-6 2^23 r) / 2^23: the one-pole coefficient to the power of the delay    (all 384 equal)
    struct MmReverbRomWords
    {
        static constexpr size_t count = 790;
        static constexpr double lineDelay[6] = {2663.0, 2447.0, 1811.0, 1621.0, 1399.0, 613.0};
        std::array<int32_t, count> words{};

        // Comb gain of line i at DEC row r, and damping coefficient of line i at DAMP row r.
        static int32_t decayWord(const size_t r, const size_t i)
        {
            const double time = 0.4 * std::pow(10.0, double(r) / 63.0);
            return detail::nearest(word23 * 0.7071067811865476 * std::pow(10.0, -3.0 * lineDelay[i] / (44100.0 * time)));
        }
        static int32_t dampingWord(const size_t r, const size_t i)
        {
            const double s = (1.0 + 25.0e-6 * word23 * double(r)) / word23;
            return detail::nearest(word23 * std::pow(1.0 - s, lineDelay[i]));
        }
        void generate()
        {
            constexpr int diffuserLength[5] = {47, 67, 101, 149, 223};
            constexpr int combModulus[6] = {2678, 2462, 1826, 1636, 2047, 1023};
            for(size_t j = 0; j < 5; ++j)
            {
                const int32_t magnitude = detail::nearest(word23 * std::exp(-8.003264e-4 * double(diffuserLength[j])));
                words[j] = j % 2 == 0 ? -magnitude : magnitude;
                words[5 + j] = diffuserLength[j] - 1;
            }
            for(size_t j = 0; j < 6; ++j) words[10 + j] = combModulus[j];
            for(size_t r = 0; r < 64; ++r)
                for(size_t i = 0; i < 6; ++i)
                {
                    words[16 + 6 * r + i] = decayWord(r, i);
                    words[406 + 6 * r + i] = dampingWord(r, i);
                }
            for(size_t i = 400; i < 406; ++i) words[i] = 0;
        }
    };

    // ---- the Monomachine delay ROM (X:$144ac7..$144cc8, 514 words; docs/MACHINES.md (MM sample-rate reduction and delay (review record))) -------------------------------------------
    struct MmDelayRomWords
    {
        static constexpr size_t count = 514;
        std::array<int32_t, count> words{};

        // [0, 129)    one-pole coefficient by a knob index: 2^23 (1 - exp(-F(exp(a + b i))))                (within 240 words, 0.003 % of full scale)
        // [129, 258)  one-pole coefficient by the delay rate: 2^23 (1 - exp(-F(0.0343209 j))), j = 1..129   (within 240 words)
        // [258, 386)  delay time units: min((i + 1) 2^15, 2^22 - 1)                                     (within one word)
        // [386, 514)  tempo divisors: floor((2^23 - 1) / (i + 1))                                       (within one word)
        // The first curve at index i (also the FM+ TONE one-pole coefficients, which are the same words): x = exp(-6.113048 + 0.0593816 i).
        static int32_t curve1(const size_t i) { return detail::onePole(std::exp(-6.113047761007055 + 0.059381583515926394 * double(i))); }
        // The second curve at step j = 1..129 of the delay rate: x = 0.0343209 j.
        static int32_t curve2(const size_t j) { return detail::onePole(0.03432090559198183 * double(j)); }
        void generate()
        {
            for(size_t i = 0; i < 129; ++i) words[i] = curve1(i);
            for(size_t m = 0; m < 129; ++m) words[129 + m] = curve2(m + 1);
            for(size_t i = 0; i < 128; ++i)
            {
                words[258 + i] = int32_t(std::min<int64_t>(int64_t(i + 1) * 32768, 4194303));
                words[386 + i] = int32_t(8388607 / int64_t(i + 1));
            }
        }
    };

    // ---- the Monomachine filter ROM (X:$141a98..$1448c5, 11,822 words; docs/MACHINES.md (MM EQ, oversampled filters, distortion and resampler (review record))) -----------------------------------------
    // One angle grid serves the whole block: w(j) = W0 2^(j / 128), 1,728 steps (13.5 octaves, 0.26 mrad to 3.0 rad). The sections, by word index
    // (the base address of each is a table base the chain reads at, so a section is a table, not a coincidence):
    //   [0, 1728)        cos w            min(round(2^23 cos w), 2^23 - 1)                      all words equal
    //   [1728, 3456)     sin w            round((2^23 - 1) sin w)                                all words equal
    //   [3456, 6830)     exp(-m w)        damping of the sections                                within one word (m = 0.70864 of the grid)
    //   [6830, 8558)     1 - exp(-F(1.5537 w))  one-pole coefficient with the soft limit F        within 742 words (0.009 % of full scale)
    //   [8558, 8814)     exp(a + b i)     distortion gain curve (-86.9 dB upward, 0.3375 dB per step)  within one word
    //   [8814, 9070)     1 - exp(-exp(a + b i))  smoothing coefficients                          all words equal
    //   [9070, 10670)    2^23 tan(w / 2) on the grid shifted by 3.932 steps                      within one word
    //   [10670, 10798)   gain A = 2^(0.078125 (i - 63)) in Q23, limited                         all words equal
    //   [10798, 10926)   K (A + 1) / 2 below unity, K A above                                    all words equal (K = 61589.17)
    //   [10926, 11054)   K (1 - A) / 2 below unity, K (1 - A) above                              all words equal
    //   [11054, 11310)   floor(-2^24 log2(1 + (j + 1) / 256)), wrapped to 24 bits               all words equal
    //   [11310, 11438)   2^23 / sqrt(a + b e^(g j) + c e^(2 g j))                                within 15 words
    //   [11438, 11566)   2^23 / (0.5 + b e^(g j))                                                within two words
    //   [11566, 11822)   distortion shaper: 1 / (1 + j^2 / A) below 33, 1 / sqrt(2 + 2 j^2 / A) above, floor 2^-1.5   within one word
    struct MmFilterRomWords
    {
        static constexpr size_t count = 11822;
        static constexpr uint32_t base = 0x141a98;
        std::array<int32_t, count> words{};

        static constexpr double w0 = 0.0002594417248;
        static double angle(const double step) { return w0 * std::exp2(step / 128.0); }

        // The soft-limited one-pole coefficient at step j of the grid (also the SWAVE DC-blocker pole table, words 6958..8557): x = 1.553741 w.
        static int32_t softCoefficient(const size_t j) { return detail::onePole(1.5537414168963106 * angle(double(j))); }
        // Smoothing coefficient i of the 256 (also the SWAVE smoothing pairs, first 224 words).
        static int32_t smoothingCoefficient(const size_t i)
        {
            constexpr double a = -7.469063617305599, b = 0.03397780304025116;
            return detail::clipPositive(detail::nearest(word23 * (1.0 - std::exp(-std::exp(a + b * double(i))))));
        }

        void generate()
        {
            for(size_t j = 0; j < 1728; ++j)
            {
                const double w = angle(double(j));
                words[j] = detail::clipPositive(detail::nearest(word23 * std::cos(w)));
                words[1728 + j] = detail::nearest(8388607.0 * std::sin(w));
                words[6830 + j] = softCoefficient(j);
            }
            constexpr double radiusScale = 0.7086385;
            for(size_t i = 0; i < 3374; ++i)
                words[3456 + i] = detail::clipPositive(detail::nearest(word23 * std::exp(-radiusScale * angle(double(i) - 1728.0))));
            for(size_t i = 0; i < 256; ++i)
            {
                words[8558 + i] = detail::nearest(std::exp(5.940700435351967 + 0.03884852775925064 * double(i)));
                words[8814 + i] = smoothingCoefficient(i);
            }
            for(size_t i = 0; i < 1600; ++i) words[9070 + i] = detail::nearest(word23 * std::tan(angle(double(i) + 3.932383438697657) / 2.0));
            constexpr double gainK = 61589.1723;
            for(size_t i = 0; i < 128; ++i)
            {
                const double a = std::exp2(0.078125 * (double(i) - 63.0));
                words[10670 + i] = detail::clipPositive(detail::nearest(word23 * a));
                words[10798 + i] = detail::nearest(gainK * (a < 1.0 ? (1.0 + a) / 2.0 : a));
                words[10926 + i] = detail::nearest(gainK * (a < 1.0 ? (1.0 - a) / 2.0 : 1.0 - a));
            }
            for(size_t j = 0; j < 256; ++j)
            {
                int32_t v = int32_t(std::floor(-16777216.0 * std::log2(1.0 + double(j + 1) / 256.0)));
                if(v < -8388608) v += 16777216;   // the table is a 24-bit word: the last entry wraps to 0
                words[11054 + j] = v;
            }
            constexpr double c13[4] = {0.44746186923412157, 4.770413463746537, 0.041392266678229594, 22.929789509417585};
            constexpr double c14[2] = {47.88211418491873, 0.03198665453289427};
            for(size_t j = 0; j < 128; ++j)
            {
                const double e = std::exp(c13[2] * double(j));
                words[11310 + j] = detail::nearest(word23 / std::sqrt(c13[0] + c13[1] * e + c13[3] * e * e));
                words[11438 + j] = detail::nearest(word23 / (0.5 + c14[0] * std::exp(c14[1] * double(j))));
            }
            constexpr double shaperA = 1079.9063375450935;
            for(size_t j = 0; j < 256; ++j)
            {
                const double x = double(j) * double(j) / shaperA;
                const double y = j < 33 ? 1.0 / (1.0 + x) : std::max(1.0 / std::sqrt(2.0 + 2.0 * x), 0.35355339059327373);
                words[11566 + j] = detail::clipPositive(detail::nearest(word23 * y));
            }
        }
    };

    // ---- SWAVE (X:$101b7b, $1435c6, $143d06, Y:$130; docs/MACHINES.md (SWAVE-PULS and SWAVE-ENS (Monomachine) machine DSP review)) ----------------------------------------------------------------
    struct MmSwaveWords
    {
        static constexpr size_t ratioCount = 513, coefficientCount = 1600, smoothCount = 224, stepCount = 517;
        std::array<int32_t, ratioCount> ratio{};
        std::array<int32_t, coefficientCount> coefficient{};
        std::array<int32_t, smoothCount> smooth{};
        std::array<int32_t, stepCount> step{};

        // Detune ratios, four rows of 128 (all 512 words equal): 2^22 (1 + i / 4096), 2^22 / (1 + i / 4096), 2^22 (1 - i / 4096), 2^22 / (1 - i / 4096).
        // The word after them is, in the original, an unrelated word of the next table that the machine reads at UNIW 127; here it continues the
        // last row (the one knob position where the original reads a stray word sounds a little different).
        // DC-blocker poles: the filter ROM's one-pole curve from step 128 (shared law, the same words as ROM section [6958, 8558)). Smoothing pairs: the ROM's smoothing curve (first 224 words).
        // Band-limited step: a 16-tap polyphase response of 32 phases, 2^22 sinc(0.8 t) Blackman(t / 16), t in samples (within one word).
        void generate()
        {
            for(size_t i = 0; i < 128; ++i)
            {
                const double d = double(i) / 4096.0;
                ratio[i] = detail::nearest(4194304.0 * (1.0 + d));
                ratio[128 + i] = detail::nearest(4194304.0 / (1.0 + d));
                ratio[256 + i] = detail::nearest(4194304.0 * (1.0 - d));
                ratio[384 + i] = detail::nearest(4194304.0 / (1.0 - d));
            }
            ratio[512] = detail::nearest(4194304.0 / (1.0 - 128.0 / 4096.0));
            for(size_t m = 0; m < coefficientCount; ++m) coefficient[m] = MmFilterRomWords::softCoefficient(128 + m);
            for(size_t i = 0; i < smoothCount; ++i) smooth[i] = MmFilterRomWords::smoothingCoefficient(i);
            constexpr double pi = 3.14159265358979323846;
            for(size_t i = 0; i < stepCount; ++i)
            {
                const double t = (double(i) - 514.0) / 32.0;
                if(std::fabs(t) > 16.0) { step[i] = 0; continue; }
                const double x = pi * t / 16.0;
                const double y = 0.8 * pi * t;
                const double sinc = std::fabs(y) < 1e-12 ? 1.0 : std::sin(y) / y;
                step[i] = detail::nearest(4194304.0 * sinc * (0.42 + 0.5 * std::cos(x) + 0.08 * std::cos(2.0 * x)));
            }
        }
    };

    // ---- GND-NOIS (X:$144e7a, 7 words; docs/MACHINES.md (Monomachine machines on the MM tracks)) ---------------------------------------------------------------------------------
    // The machine colours its Fibonacci noise with a third-order filter. Its recursive taps are the ones of the published third-order pink-noise
    // filter (poles 2.494956, -2.017266, 0.522189) divided by the four of the final shift; the four forward taps are the published zeros times one
    // fitted gain. Six of the seven words equal the original, one is one word off.
    struct MmNoiseTapsWords
    {
        std::array<int32_t, 7> words{};
        void generate()
        {
            constexpr double zeros[4] = {-0.004408786, 0.050612699, -0.095993537, 0.049922035};   // oldest sample first
            constexpr double poles[3] = {0.5221894, -2.017265875, 2.494956002};
            constexpr double gain = 0.9098372233886718;
            for(size_t i = 0; i < 4; ++i) words[i] = detail::nearest(zeros[i] * gain * word23);
            for(size_t i = 0; i < 3; ++i) words[4 + i] = detail::nearest(poles[i] / 4.0 * word23);
        }
    };

    // ---- the CPU one-pole table T[0..255] (CPU $24da14; docs/DSP-MD.md (Echo filter map: original data traced, analytic law unresolved)) ----------------------------------------------------------------
    // Read by the Echo and Gate Box HP / LP writers (word 8388607 - T[index]), the Dynamix sidechain word (T[255 - index]) and P-I-BD's HAMR and DAMP.
    // T[i] is the pole of a one-pole filter, 2^23 exp(-w(i)) - 1, and ln w(i) is a smooth function of the knob index. The original generator is
    // unknown (the table is uploaded data); the fit is two polynomials of ln w over u = (i - 100) / 100 (i < 230, degree 8) and u = (i - 235) / 100
    // (i >= 230, degree 5), and the last entry is the round number 1,000,000. Fitted, not derived: at most 5,041 words off (0.06 % of full scale, 0.21 %
    // in the cutoff w), rms 820; the earlier one-exponential law was about 3 % off in the cutoff and the Dynamix path read it as the wrong quantity.
    struct EchoFilterWords
    {
        static constexpr size_t count = 256;
        std::array<int32_t, count> words{};
        void generate()
        {
            constexpr double low[9] = {-0.008135732765146543, 0.16214703551129467, -0.050219673981005075, 0.021899118577658975, -0.0776065995319306,
                                       0.33054557384157274, -0.485108540883735, 1.409284647457003, -3.0556257609644883};
            constexpr double high[6] = {-2623.687293195386, 445.08686206376217, -19.51335506522801, 6.028862755602499, 6.010944456456247, -0.4721126509403909};
            for(size_t i = 0; i < count - 1; ++i)
            {
                const bool upper = i >= 230;
                const double u = (double(i) - (upper ? 235.0 : 100.0)) / 100.0;
                double lnW = 0.0;
                if(upper) for(const double c : high) lnW = lnW * u + c;
                else for(const double c : low) lnW = lnW * u + c;
                words[i] = int32_t(std::floor(word23 * std::exp(-std::exp(lnW)) + 0.5)) - 1;
            }
            words[count - 1] = 1000000;
        }
    };
}
