#pragma once

#include "fnaMmSwaveRom.h"
#include "fnaRomTablesGate.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmFilterRom.h"
#include "romTables/mmVo6Formant.h"
#include "romTables/mmVo6Phoneme.h"

#include <array>
#include <cmath>
#include <cstdint>

// The tables VO-6 reads (docs/MACHINES.md (VO-6 (Monomachine) machine DSP review) "Data dependency audit"), addressed like the original's flat memory: x(address) and y(address), zero
// outside the windows. Four families, each with its original data (engine/romTables) and an FNA alternative selected by TableSource:
//   * the resonator cosine curve, X:$141b23 + 0..$614 (1557 words), a window of the filter ROM block; the alternative is cos(A 2^(i/128)) (<= 1 LSB off);
//   * the resonator input gain curves, Y:$1001d1 + k 0x620 (four 1568-word curves); the alternative is a closed form (about 1 % off, see the review);
//   * the logarithm mantissa curve of the vowel level, X:$1445c6 + 0..255; the alternative is an exact closed form (-2^24 log2((257 + j) / 256), wrapped);
//   * the phoneme tables (setup immediates of the 21 trigger routines and the constants of the 21 frame routines): the alternative is a designed
//     placeholder set (not the original consonants).
// The pitch table (X:$140000..$1407ff) and the band-limited step table (Y:$130..) are the SWAVE family's (SwaveRom) and are read through it.
namespace fna::mm
{
    struct Vo6FormantTables
    {
        static constexpr uint32_t cosineBase = 0x141b23, cosineCount = 0x615;
        static constexpr uint32_t gainBase = 0x1001d1, gainStride = 0x620, gainCount = 4 * 0x620;
        static constexpr uint32_t logBase = 0x1445c6, logCount = 256;

        void original()
        {
            namespace t = fna::romTables;
            for(uint32_t i = 0; i < cosineCount; ++i) cosine[i] = rom(cosineBase + i);
            for(uint32_t i = 0; i < logCount; ++i) logCurve[i] = rom(logBase + i);
            for(uint32_t i = 0; i < gainCount; ++i) gain[i] = i < t::mmVo6FormantCount ? t::mmVo6Formant[i] : 0;
        }
        // Closed forms. The cosine: cos of an angle that doubles every 128 words (A fitted to the original: at most 3 LSB off). The log curve: exact.
        // The gain curves: c_k sqrt(4 r_k sin^2(theta) + (1 - r_k)^2) with the fitted pairs below (about 1 % off).
        void generate()
        {
            constexpr double angleScale = 0.000550731217783634, octaveStep = 0.005415212170766769;   // the angle doubles every 128 words (fitted: the ratio is 2^(1/128) to 1e-7)
            constexpr double c[4] = {0.05969567, 0.07316827, 0.08455155, 0.10370868}, r[4] = {0.98996533, 0.98498598, 0.98003205, 0.97019926};
            // Not vectorised: Emscripten's LLVM crashes in instruction selection on the llround of a -msimd128 vector (table setup, runs once).
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
            for(uint32_t i = 0; i < gainStride; ++i)
            {
                const double theta = angleScale * std::exp(octaveStep * double(i));
                if(i < cosineCount) cosine[i] = int32_t(std::min<int64_t>(8388607, std::llround(std::cos(theta) * 8388608.0)));
                const double s = std::sin(theta);
                for(uint32_t k = 0; k < 4; ++k)
                    gain[k * gainStride + i] = int32_t(std::llround(c[k] * std::sqrt(4.0 * r[k] * s * s + (1.0 - r[k]) * (1.0 - r[k])) * 8388608.0));
            }
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
            for(uint32_t j = 0; j < logCount; ++j)
            {
                const int64_t w = int64_t(std::floor(-16777216.0 * std::log2(double(257 + j) / 256.0)));
                logCurve[j] = int32_t(((w + 0x800000) & 0xffffff) - 0x800000);
            }
        }
        std::array<int32_t, cosineCount> cosine{};
        std::array<int32_t, gainCount> gain{};
        std::array<int32_t, logCount> logCurve{};
    private:
        static int32_t rom(const uint32_t address)
        {
            const uint32_t i = address - fna::romTables::mmFilterRomBase;
            return i < fna::romTables::mmFilterRom.size() ? fna::romTables::mmFilterRom[i] : 0;
        }
    };

    // The 21 consonants: per phoneme the setup row of the trigger (17 words) and the constants of its frame routine (10 words), see Vo6Voice.
    struct Vo6PhonemeTables
    {
        static constexpr int phonemes = 21, setupColumns = 17, frameColumns = 10;
        void original()
        {
            namespace t = fna::romTables;
            for(size_t i = 0; i < setup.size(); ++i) setup[i] = i < t::mmVo6SetupCount ? t::mmVo6Setup[i] : 0;
            for(size_t i = 0; i < frame.size(); ++i) frame[i] = i < t::mmVo6FrameCount ? t::mmVo6Frame[i] : 0;
        }
        // A designed consonant set (independent of the original's numbers): the engine's 21 frame routines keep their structure (which formant offsets a
        // phoneme moves, whether it filters the noise or the vowel, how it ducks the vowel), and each is given the acoustics of a consonant class from
        // published data: place of articulation by the second-formant locus (Delattre, Liberman and Cooper 1955, "Acoustic loci and transitional cues for
        // consonants": labial about 720 Hz, alveolar 1800 Hz, velar 2300..3000 Hz), sonorant formants (Klatt 1980, "Software for a cascade/parallel formant
        // synthesizer": /w/ 290/610, /j/ 260/2070/3020, /l/ 360/1300/2800 Hz) and fricative noise bands (Stevens 1998, "Acoustic Phonetics", ch. 8:
        // /s/ above 4 kHz, /sh/ 2.5..3.5 kHz, /f/ and /th/ diffuse and weak, /h/ broad). The names are the design's, the original has none. Positions are
        // formant frequencies mapped through the resonator curve (angle 2 pi f / 44100 = A 2^(i/128)); the noise filter is an RBJ band-pass.
        void generate()
        {
            struct Spec { double f1, f2, f3, noiseHz, q, level, hold; };
            //                   F1   F2    F3   noise  Q   level hold(blocks)
            constexpr Spec spec[phonemes] = {
                {500, 1500, 2500, 1800, 0.5, 0.30, 30},   // 0  h: broad, the vowel's own formants
                {290, 610, 2150, 800, 1.0, 0.25, 40},     // 1  w
                {250, 720, 2300, 1000, 1.2, 0.60, 12},    // 2  b (labial burst)
                {200, 1800, 2700, 4000, 1.5, 0.70, 10},   // 3  d (alveolar burst)
                {350, 1300, 1600, 2000, 1.0, 0.40, 40},   // 4  r (low F3)
                {250, 1000, 2200, 800, 2.0, 0.35, 50},    // 5  m (nasal murmur)
                {260, 2070, 3020, 2500, 1.0, 0.20, 40},   // 6  j
                {360, 1300, 2800, 1500, 1.0, 0.30, 40},   // 7  l
                {300, 2000, 2900, 3000, 2.0, 0.70, 45},   // 8  sh
                {400, 1400, 2400, 6000, 0.8, 0.45, 45},   // 9  f (weak, diffuse)
                {400, 1400, 2400, 4500, 1.0, 0.40, 40},   // 10 th
                {250, 1000, 2200, 1200, 1.2, 0.45, 35},   // 11 v
                {360, 1300, 2800, 1800, 1.0, 0.30, 40},   // 12 l (dark)
                {300, 1700, 2600, 1500, 1.0, 0.30, 50},   // 13 n
                {250, 2300, 3000, 3000, 1.5, 0.60, 12},   // 14 g (palatal)
                {300, 1800, 2700, 6500, 3.0, 0.80, 50},   // 15 s
                {300, 1800, 2700, 6000, 2.5, 0.60, 45},   // 16 z
                {250, 2900, 3200, 3500, 1.5, 0.65, 12},   // 17 k (velar burst)
                {300, 2000, 2900, 3200, 2.0, 0.70, 30},   // 18 ch
                {300, 2000, 2900, 2800, 2.0, 0.55, 40},   // 19 zh
                {300, 2000, 2900, 3000, 2.0, 0.60, 28},   // 20 dzh
            };
            constexpr double pi = 3.14159265358979323846, angleScale = 0.000550731217783634, fs = 44100.0;
            const auto position = [&](const double hz) { return std::log2(2.0 * pi * hz / (fs * angleScale)) * 128.0 / 1556.0; };
            const auto word = [](const double v) { return int32_t(std::llround(std::max(-1.0, std::min(0.9999999, v)) * 8388608.0)); };
            for(int p = 0; p < phonemes; ++p)
            {
                const Spec& c = spec[p];
                int32_t* s = &setup[size_t(p * setupColumns)];
                // envelopes: attack 1/8 of the level range per block, hold by CLEN, fall by steps over x21 blocks then release; the vowel fades first
                s[0] = 0x100000; s[1] = 1; s[2] = int32_t(c.hold); s[3] = int32_t(0x7eb852 / (c.hold * 4 + 1)); s[4] = 0x60000;
                s[5] = 0x10; s[6] = 1; s[7] = 0x20000; s[8] = 1; s[9] = 1; s[10] = 1; s[11] = 0; s[12] = 1; s[13] = 0x10 + p;
                s[14] = 1; s[15] = word(c.level * 0.25); s[16] = word(c.level * 0.75);
                int32_t* f = &frame[size_t(p * frameColumns)];
                f[0] = word(position(c.f1)); f[1] = word(position(c.f2)); f[2] = word(position(c.f3));
                f[3] = 0x300000; f[4] = 0x500000;
                const double w0 = 2.0 * pi * c.noiseHz / fs, alpha = std::sin(w0) / (2.0 * c.q), a0 = 1.0 + alpha;
                // output = 2 (c0 x + c1 x1 + c2 x2 - c3 y1 - c4 y2): half the usual coefficients
                f[5] = word(alpha / a0 / 2.0 * 2.0); f[6] = 0; f[7] = word(-alpha / a0 / 2.0 * 2.0); f[8] = word(-2.0 * std::cos(w0) / a0 / 2.0); f[9] = word((1.0 - alpha) / a0 / 2.0);
            }
        }
        [[nodiscard]] int32_t s(const int p, const int column) const { return setup[size_t(p * setupColumns + column)]; }
        [[nodiscard]] int32_t f(const int p, const int column) const { return frame[size_t(p * frameColumns + column)]; }
        std::array<int32_t, phonemes * setupColumns> setup{};
        std::array<int32_t, phonemes * frameColumns> frame{};
    };

    // The tables of VO-6 as the voice reads them: formant curves, phoneme tables, and the SWAVE family's pitch and step tables through SwaveRom.
    class Vo6Rom
    {
    public:
        explicit Vo6Rom(const SwaveRom& swave, const TableSource source = TableSource::Original) : m_swave(&swave)
        {
            if(effectiveTableSource(source) == TableSource::Original) { m_formant.original(); m_phoneme.original(); }
            else { m_formant.generate(); m_phoneme.generate(); }
        }
        Vo6Rom(const Vo6Rom& other) : m_swave(other.m_swave), m_formant(other.m_formant), m_phoneme(other.m_phoneme) {}
        [[nodiscard]] int32_t x(const uint32_t a) const
        {
            if(a >= Vo6FormantTables::cosineBase && a - Vo6FormantTables::cosineBase < Vo6FormantTables::cosineCount) return m_formant.cosine[a - Vo6FormantTables::cosineBase];
            if(a >= Vo6FormantTables::logBase && a - Vo6FormantTables::logBase < Vo6FormantTables::logCount) return m_formant.logCurve[a - Vo6FormantTables::logBase];
            // the rest of the filter ROM block (a formant position a little outside 0..1 reads the neighbouring words of the cosine curve)
            if(a >= fna::romTables::mmFilterRomBase && a - fna::romTables::mmFilterRomBase < fna::romTables::mmFilterRom.size()) return fna::romTables::mmFilterRom[a - fna::romTables::mmFilterRomBase];
            return m_swave->x(a);
        }
        [[nodiscard]] int32_t y(const uint32_t a) const
        {
            if(a >= Vo6FormantTables::gainBase && a - Vo6FormantTables::gainBase < Vo6FormantTables::gainCount) return m_formant.gain[a - Vo6FormantTables::gainBase];
            return m_swave->y(a);
        }
        [[nodiscard]] int32_t setup(const int phoneme, const int column) const { return m_phoneme.s(phoneme, column); }
        [[nodiscard]] int32_t frame(const int phoneme, const int column) const { return m_phoneme.f(phoneme, column); }
        [[nodiscard]] const Vo6FormantTables& formant() const { return m_formant; }
        [[nodiscard]] const swave::SwaveFloatTables& floatTables() const { return m_swave->floatTables(); }   // the float voice's step taps
    private:
        const SwaveRom* m_swave;
        Vo6FormantTables m_formant;
        Vo6PhonemeTables m_phoneme;
    };
}
