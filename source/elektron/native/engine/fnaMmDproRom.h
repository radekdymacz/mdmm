#pragma once
// The data the Monomachine DPRO machines (DPRO-WAVE, DPRO-BBOX, DPRO-DDRW, DPRO-DENS; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)) read, addressed like the
// original's flat memory. Two classes, kept apart on purpose (docs/PROVENANCE.md, docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)):
//   * RECORDED AUDIO: the 33 wave blocks of DPRO-WAVE (Y:$101d7b, 8,448 words) and the 24 samples of DPRO-BBOX (Y:$103e7b..$1134c3,
//     63,049 words), 12-bit codes two to a word, and the sample start table (Y:$147632). Original = engine/romTables/mmDpro{Wave,Sample,Start}.h
//     (owner decision 2026-10-17 for factory samples, by analogy: allowed until release, flagged NOT RELEASABLE); FNA = designed placeholders
//     of the same layout (DproAudio::generate), to be replaced before any release.
//   * DERIVED NUMBERS: the pitch table (X:$140000, PitchIncrementTable), the SWAVE detune rows and the two small DPRO-DDRW/DENS lookups
//     (a reciprocal table and a mask table, exact closed forms below), the decimating filter's eleven constants.
#include "fnaMmDecimatorFloat.h"
#include "fnaMmDproKernel.h"
#include "fnaMmDsp.h"
#include "fnaMmSwaveRom.h"
#include "fnaMmTables.h"
#include "fnaOriginalSamples.h"
#include "fnaTableSourceKind.h"
#include "romTables/mmDproFilter.h"
#include "romTables/mmDproKernelX1.h"
#include "romTables/mmDproKernelX2.h"
#include "romTables/mmDproKernelY.h"
#include "romTables/mmDproRecip.h"
#include "romTables/mmDproRows.h"
#include "romTables/mmDproSample.h"
#include "romTables/mmDproStart.h"
#include "romTables/mmDproWaveMemory.h"
#include "romTables/mmDproWave.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#ifdef FNA_DPRO_TRACE
namespace fna::mm { void dproMiss(uint32_t); void dproRead(uint32_t); }
#endif
namespace fna::mm
{
    // Y memory of the recorded audio: one flat window from the first wave word to the end marker of the sample table.
    class DproAudio
    {
    public:
        static constexpr uint32_t waveBase = 0x101d7b, waveWords = 8448;            // 33 blocks of 256 words
        static constexpr uint32_t sampleBase = 0x103e7b, sampleWords = 63049;       // 24 samples
        static constexpr uint32_t windowEnd = sampleBase + sampleWords;             // 0x1134c4, the start table's end marker
        static constexpr uint32_t startBase = 0x147632, startCount = 25;
        static constexpr size_t sampleCount = 24;

        explicit DproAudio(const TableSource source = defaultTableSource())
        {
            m_words.assign(windowEnd - waveBase, 0);
            if(effectiveTableSource(source) == TableSource::Original) loadOriginal(); else generate();
        }
        // Y word at a flat address; zero outside the window (the CPU's contract keeps every read inside it).
        [[nodiscard]] int32_t y(const uint32_t a) const
        {
#ifdef FNA_DPRO_TRACE
            fna::mm::dproRead(a);
#endif
            if(a >= waveBase && a < windowEnd) return m_words[a - waveBase];
            if(a >= startBase && a < startBase + startCount) return m_start[a - startBase];
#ifdef FNA_DPRO_TRACE
            fna::mm::dproMiss(a);
#endif
            return 0;
        }
        [[nodiscard]] bool original() const { return m_original; }
    private:
        void loadOriginal()
        {
            namespace t = fna::romTables;
            m_original = true;
            if(t::mmDproWaveCount != waveWords || t::mmDproSampleCount != sampleWords || t::mmDproStartCount != startCount) return;
            for(uint32_t i = 0; i < waveWords; ++i) m_words[i] = t::mmDproWave[i];
            for(uint32_t i = 0; i < sampleWords; ++i) m_words[sampleBase - waveBase + i] = t::mmDproSample[i];
            for(uint32_t i = 0; i < startCount; ++i) m_start[i] = t::mmDproStart[i];
        }
        // The FNA placeholders (TO BE REPLACED before any release; docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review)): 33 wave blocks of 512 12-bit samples (block k: a
        // band-limited mix of its first k+1 harmonics with a falling 1/h law, a sine at block 0), 24 samples of 2,600 words with a decaying
        // sine sweep (even numbers) or a decaying noise burst (odd numbers). Same address layout as the original: the sample table's
        // window ends at the same end marker.
        void generate()
        {
            m_original = false;
            constexpr double twoPi = 6.283185307179586476925286766559;
            auto pack = [](const int hi, const int lo) { return int32_t(((hi & 0xfff) << 12) | (lo & 0xfff)) << 8 >> 8; };
            for(uint32_t block = 0; block < 33; ++block)
                for(uint32_t w = 0; w < 256; ++w)
                {
                    int code[2];
                    for(int half = 0; half < 2; ++half)
                    {
                        const double ph = twoPi * double(2 * w + uint32_t(half)) / 512.0;
                        double v = 0;
                        for(uint32_t h = 1; h <= block + 1; ++h) v += std::sin(ph * double(h)) / double(h);
                        v *= 0.8 / (block == 0 ? 1.0 : 1.4);
                        code[half] = int(std::lround(v * 1900.0));
                    }
                    m_words[waveBase - waveBase + block * 256 + w] = pack(code[0], code[1]);
                }
            uint32_t at = sampleBase;
            uint32_t noise = 0x1f2e3d4cu;
            for(uint32_t s = 0; s < sampleCount; ++s)
            {
                const uint32_t length = s + 1 == sampleCount ? windowEnd - at : sampleWords / uint32_t(sampleCount);
                m_start[s] = int32_t(at);
                for(uint32_t w = 0; w < length; ++w)
                {
                    int code[2];
                    for(int half = 0; half < 2; ++half)
                    {
                        const double t = double(2 * w + uint32_t(half)) / double(2 * length);
                        const double env = std::exp(-6.0 * t);
                        double v;
                        if(s % 2 == 0) v = std::sin(twoPi * (40.0 + 140.0 * std::exp(-9.0 * t)) * t * 6.0 * (1.0 + 0.05 * double(s)));
                        else { noise = noise * 1664525u + 1013904223u; v = (double(noise >> 20) / 2048.0 - 1.0); }
                        code[half] = int(std::lround(v * env * 1800.0));
                    }
                    m_words[at - waveBase + w] = pack(code[0], code[1]);
                }
                at += length;
            }
            m_start[sampleCount] = int32_t(windowEnd);
            takeRecorded();
        }
        // A build with the original recordings (fnaOriginalSamples.h) plays those: the waves, and the 24 drums one after another when all are there.
        void takeRecorded()
        {
            const auto& recorded = originalSamples();
            if(recorded.dproWaves.is(waveWords)) std::copy_n(recorded.dproWaves.words, waveWords, m_words.begin());
            size_t total = 0;
            for(const auto& drum : recorded.dproDrums) { if(!drum.words || !drum.count) return; total += drum.count; }
            if(total > sampleWords) return;
            auto to = m_words.begin() + (sampleBase - waveBase);
            std::fill(to, m_words.end(), 0);
            uint32_t at = sampleBase;
            for(size_t s = 0; s < sampleCount; ++s)
            {
                const auto& drum = recorded.dproDrums[s];
                m_start[s] = int32_t(at);
                to = std::copy_n(drum.words, drum.count, to);
                at += uint32_t(drum.count);
            }
            m_start[sampleCount] = int32_t(at);
        }
        std::vector<int32_t> m_words;
        std::array<int32_t, startCount> m_start{};
        bool m_original = false;
    };

    // The decimating filter's ten section coefficients and input gain of DPRO-WAVE and DPRO-BBOX (code immediates; the two machines use the
    // same words, only the output shift differs: 5 and 7). Original = engine/romTables/mmDproFilter.h; FNA = a mean of the four samples of
    // an output frame with the original's DC gain (measured with the original constants: fnaMmDproTest).
    class DproFilterTable
    {
    public:
        explicit DproFilterTable(const TableSource source = defaultTableSource()) : m_original(effectiveTableSource(source) == TableSource::Original)
        {
            for(size_t i = 0; i < m_words.size(); ++i) m_words[i] = m_original ? fna::romTables::mmDproFilter[i] : 0;
            if(m_original) { m_float5 = FloatDecimator(m_words.data(), m_words[10], 2, 5); m_float7 = FloatDecimator(m_words.data(), m_words[10], 2, 7); }
        }
        [[nodiscard]] bool original() const { return m_original; }
        [[nodiscard]] const int32_t* coefficients() const { return m_words.data(); }
        [[nodiscard]] int32_t inputGain() const { return m_words[10]; }
        // The float voices' form of the same filter (fnaMmDecimatorFloat.h) at output shift 5 (DPRO-WAVE) and 7 (DPRO-BBOX); valid when original().
        [[nodiscard]] const FloatDecimator& floatDecimator(const int shift) const { return shift == 7 ? m_float7 : m_float5; }
    private:
        std::array<int32_t, 11> m_words{};
        bool m_original;
        FloatDecimator m_float5{}, m_float7{};
    };

    // The wave memory of DPRO-DDRW and DPRO-DENS: Y:$14f800..$16ffff, a 2,048-word lead-in and 64 frames of 2,048 words (the same words are X memory).
    // Frame layout (recovered, docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review) section 8): mip level k (k = 0..8) is a block of N = 1024 >> k words at frame offset 0x800 - (0x800 >> k), the words
    // are 24-bit samples of one cycle of the wave band-limited to N / 2 harmonics; the oscillator reads the level's block as its samples (stream r4) and the block
    // in front of it (2 N words, the previous level's block, or the previous frame for level 0) as pairs whose low bytes form a second 16-bit value that it blends in.
    // Original = engine/romTables/mmDproWaveMemory.h (recorded audio content, E12 rule). FNA = 64 designed waves (generate): the low bytes are zero, so the
    // blend term is zero and only the level's own samples sound.
    class DproWaveMemory
    {
    public:
        static constexpr uint32_t base = 0x14f800, count = 133120, frame = 2048, frames = 64, firstFrame = 2048;
        explicit DproWaveMemory(const TableSource source = defaultTableSource()) : m_words(count, 0), m_original(effectiveTableSource(source) == TableSource::Original)
        {
            namespace t = fna::romTables;
            if(m_original && t::mmDproWaveMemoryCount == count) for(uint32_t i = 0; i < count; ++i) m_words[i] = t::mmDproWaveMemory[i];
            else generate();
        }
        [[nodiscard]] int32_t y(const uint32_t a) const { return a >= base && a - base < count ? m_words[a - base] : 0; }
        [[nodiscard]] const int32_t* data() const { return m_words.data(); }   // the float voices' direct reads (base .. base + count)
        [[nodiscard]] bool original() const { return m_original; }
        // A frame of this copy: `words` holds its levels one after the other (2,044 words, 1,024 to 4 a level).
        static constexpr uint32_t frameWords = 2044;
        void setFrame(const uint32_t w, const int32_t* const words)
        {
            if(w < frames) std::copy_n(words, frameWords, m_words.begin() + firstFrame + w * frame);
        }
        [[nodiscard]] const int32_t* frameData(const uint32_t w) const { return m_words.data() + firstFrame + (w < frames ? w : 0) * frame; }
    private:
        // Wave w: w < 32 an additive family from a sine to a bright saw-like series (harmonic h at h^-1 exp(-(h - 1) k), k falling with w); w >= 32 a phase-modulated
        // sine (sin(t + b sin(r t)), b rising with w, r = 1..4) whose spectrum is taken by a discrete Fourier transform. Every wave peaks at 3110 x 256 (the level of the
        // original waves) at level 0; the lower levels keep only the harmonics a block of N words can hold (N / 2 - 1).
        void generate()
        {
            // A build with the original recordings (fnaOriginalSamples.h) plays those; the lead-in before the first wave stays silent.
            if(const auto& recorded = originalSamples().dproFrames; recorded.is(size_t(frames) * frame))
            {
                std::copy_n(recorded.words, recorded.count, m_words.begin() + firstFrame);
                return;
            }
            constexpr double twoPi = 6.283185307179586476925286766559;
            constexpr int cycle = 1024, maxHarmonic = 511;
            std::array<double, cycle> cosTable{}, sinTable{};
            for(int i = 0; i < cycle; ++i) { cosTable[size_t(i)] = std::cos(twoPi * double(i) / cycle); sinTable[size_t(i)] = std::sin(twoPi * double(i) / cycle); }
            std::array<double, maxHarmonic + 1> sine{}, cosine{};
            std::array<double, cycle> signal{};
            for(uint32_t w = 0; w < frames; ++w)
            {
                sine.fill(0.0); cosine.fill(0.0);
                if(w < 32)
                {
                    const double u = double(w) / 31.0, decay = 3.0 * (1.0 - u) * (1.0 - u) + 0.002;
                    for(int h = 1; h <= maxHarmonic; ++h) sine[size_t(h)] = std::exp(-double(h - 1) * decay) / double(h);
                }
                else
                {
                    const double depth = 4.0 * double(w - 32) / 31.0 + 0.05;
                    const int ratio = 1 + int((w - 32) % 4);
                    for(int n = 0; n < cycle; ++n) signal[size_t(n)] = std::sin(twoPi * double(n) / cycle + depth * sinTable[size_t((n * ratio) % cycle)]);
                    for(int h = 1; h <= maxHarmonic; ++h)
                    {
                        double a = 0.0, b = 0.0;
                        for(int n = 0; n < cycle; ++n) { const int k = (h * n) % cycle; a += signal[size_t(n)] * sinTable[size_t(k)]; b += signal[size_t(n)] * cosTable[size_t(k)]; }
                        sine[size_t(h)] = 2.0 * a / cycle; cosine[size_t(h)] = 2.0 * b / cycle;
                    }
                }
                const auto level = [&](const int k, const int n) {
                    const int length = cycle >> k, top = length / 2 - 1;
                    double v = 0.0;
                    for(int h = 1; h <= top; ++h) { const int idx = int((int64_t(h) * n * (cycle / length)) % cycle); v += sine[size_t(h)] * sinTable[size_t(idx)] + cosine[size_t(h)] * cosTable[size_t(idx)]; }
                    return v;
                };
                double peak = 1e-9;
                for(int n = 0; n < cycle; ++n) peak = std::max(peak, std::fabs(level(0, n)));
                const double scale = 3110.0 / peak;
                const uint32_t start = firstFrame + w * frame;
                for(int k = 0; k <= 8; ++k)
                {
                    const uint32_t offset = 0x800u - (0x800u >> k);
                    for(int n = 0; n < (cycle >> k); ++n) m_words[start + offset + uint32_t(n)] = int32_t(std::lround(level(k, n) * scale)) * 256;
                }
            }
        }
        std::vector<int32_t> m_words;
        bool m_original;
    };

    // The mip-level rows of DDRW and DENS at X:$147cc0..$147cfa: for the row position j = 0..19 (the leading-bit count of the scaled increment) a shift count, the
    // wave offset of the level and its length mask, three rows 0x14 apart. FNA = the closed form (all 54 words equal).
    class DproRows
    {
    public:
        static constexpr uint32_t base = 0x147cc0, count = 59, rowStart = 0x147cc5;   // the five words below rowStart are opcodes of DPRO-DDRW (read as data at very low pitches)
        explicit DproRows(const TableSource source = defaultTableSource())
        {
            namespace t = fna::romTables;
            if(effectiveTableSource(source) == TableSource::Original && t::mmDproRowsCount == count) for(uint32_t i = 0; i < count; ++i) m_words[i] = t::mmDproRows[i];
            else generate();
        }
        [[nodiscard]] int32_t word(const uint32_t a) const { return a >= base && a - base < count ? m_words[a - base] : 0; }
    private:
        void generate()
        {
            for(uint32_t i = rowStart - base; i < count; ++i)
            {
                const uint32_t row = (i - (rowStart - base)) / 0x14, j = (i - (rowStart - base)) % 0x14;
                const int32_t shift = std::min<int32_t>(std::max<int32_t>(int32_t(j) - 4, 0), 8);
                m_words[i] = row == 0 ? shift : row == 1 ? 0x150000 + 0x800 - (0x800 >> shift) : 0x3ff >> shift;
            }
        }
        std::array<int32_t, count> m_words{};
    };

    // DPRO-DDRW's reciprocal table X:$144c49..$144cc8: about 0x7fffff / (i + 1). FNA = the rounded quotient (121 of 128 words equal).
    class DproRecip
    {
    public:
        static constexpr uint32_t base = 0x144c49, count = 128;
        explicit DproRecip(const TableSource source = defaultTableSource())
        {
            namespace t = fna::romTables;
            for(uint32_t i = 0; i < count; ++i)
                m_words[i] = effectiveTableSource(source) == TableSource::Original && t::mmDproRecipCount == count ? t::mmDproRecip[i] : int32_t(std::lround(8388607.0 / double(i + 1)));
        }
        [[nodiscard]] int32_t word(const uint32_t a) const { return a >= base && a - base < count ? m_words[a - base] : 0; }
    private:
        std::array<int32_t, count> m_words{};
    };

    // The resampler kernel of DDRW and DENS in the low X/Y memory (Y:$334..$433, X:$394..$3b3 and X:$3f4..$413): the template every block starts from.
    // The tables hold, for each of 32 sub-sample phases (phi = -16..15) and the five lane positions m = 8..12 around the interpolation point, a value V and a slope D:
    // the output is the sum over m of lane[m] (V + 2 s D), s the position inside the phase (recovered by probing the original resampler, docs/MACHINES.md (DPRO machines (Monomachine DigiPRO): sample-asset audit and machine DSP review) section 8):
    //   Y tap 0 -> (m8, D)  1 -> (m8, V)  2 -> (m9, D)  3 -> (m10, D)  4 -> (m10, V)  5 -> (m11, D)  6 -> (m11, V)  7 -> (m12, V);  X:$394 -> (m9, V);  X:$3f4 -> (m12, D)
    // at word index phi + 16 of each row, a word T being a gain of T / 2^23. The original's point of interpolation for the fraction F is 9.5 + F - 1/32 (lane offsets)
    // and its response is a smooth low-pass of unit gain and inverted sign. FNA = a Hann-windowed sinc of half-width 2.5 lane samples (cutoff 0.66 of Nyquist), normalised per
    // phase, same centre and sign.
    class DproKernel
    {
    public:
        explicit DproKernel(const TableSource source = defaultTableSource())
        {
            namespace t = fna::romTables;
            if(effectiveTableSource(source) != TableSource::Original) generate();
            else
            {
                if(t::mmDproKernelYCount == 256) for(uint32_t i = 0; i < 256; ++i) m_low.y[0x334 + i] = t::mmDproKernelY[i];
                if(t::mmDproKernelX1Count == 32) for(uint32_t i = 0; i < 32; ++i) m_low.x[0x394 + i] = t::mmDproKernelX1[i];
                if(t::mmDproKernelX2Count == 32) for(uint32_t i = 0; i < 32; ++i) m_low.x[0x3f4 + i] = t::mmDproKernelX2[i];
            }
            m_float = dpro::FloatKernel(m_low);
        }
        [[nodiscard]] const dpro::Low& low() const { return m_low; }
        // The same kernel as floats for the float voices (fnaMmDproKernel.h resampleToFloat).
        [[nodiscard]] const dpro::FloatKernel& floatKernel() const { return m_float; }
    private:
        // value of the interpolation kernel for lane offset m at the phase grid point g (0..32, the fraction g / 32), normalised to a sum of one over m = 8..12
        static double response(const int m, const int g)
        {
            constexpr double pi = 3.14159265358979323846, halfWidth = 2.5, cutoff = 0.33;
            const auto raw = [&](const int lane) {
                const double t = double(lane) - (9.5 + double(g) / 32.0 - 1.0 / 32.0);
                if(std::fabs(t) >= halfWidth) return 0.0;
                const double x = 2.0 * cutoff * t;
                const double sinc = std::fabs(x) < 1e-12 ? 1.0 : std::sin(pi * x) / (pi * x);
                return sinc * 0.5 * (1.0 + std::cos(pi * t / halfWidth));
            };
            double sum = 0.0;
            for(int lane = 8; lane <= 12; ++lane) sum += raw(lane);
            return raw(m) / sum;
        }
        void generate()
        {
            for(int i = 0; i < 32; ++i)
            {
                const int g = (i + 16) % 32;                     // the phase index phi = i - 16 is the fraction (phi mod 32) / 32
                const int next = g + 1;
                const auto word = [&](const double gain) { return int32_t(std::lround(-gain * 8388608.0)); };
                const auto v = [&](const int m) { return response(m, g); };
                const auto d = [&](const int m) { return 0.5 * (response(m, next) - response(m, g)); };
                m_low.y[size_t(0x334 + 0 * 32 + i)] = word(d(8));   m_low.y[size_t(0x334 + 1 * 32 + i)] = word(v(8));
                m_low.y[size_t(0x334 + 2 * 32 + i)] = word(d(9));   m_low.y[size_t(0x334 + 3 * 32 + i)] = word(d(10));
                m_low.y[size_t(0x334 + 4 * 32 + i)] = word(v(10));  m_low.y[size_t(0x334 + 5 * 32 + i)] = word(d(11));
                m_low.y[size_t(0x334 + 6 * 32 + i)] = word(v(11));  m_low.y[size_t(0x334 + 7 * 32 + i)] = word(v(12));
                m_low.x[size_t(0x394 + i)] = word(v(9));            m_low.x[size_t(0x3f4 + i)] = word(d(12));
            }
        }
        dpro::Low m_low{};
        dpro::FloatKernel m_float{};
    };

    struct DproTables
    {
        const PitchIncrementTable* increment = nullptr;
        const DproAudio* audio = nullptr;                 // DPRO-WAVE and DPRO-BBOX
        const DproFilterTable* filter = nullptr;
        const DproWaveMemory* waves = nullptr;            // DPRO-DDRW and DPRO-DENS
        const DproKernel* kernel = nullptr;
        const DproRows* rows = nullptr;
        const DproRecip* recip = nullptr;
        const SwaveRom* swave = nullptr;                  // the SWAVE-ENS ratio row (DENS) and the SWAVE-SAW detune rows (DDRW)
    };

    // DPRO-DDRW's view of memory outside the low X/Y: the pitch table, the detune rows, the reciprocal table, the mip rows (X) and the wave memory (Y).
    struct DdrwProductEnv
    {
        const DproTables& t;
        [[nodiscard]] int32_t x(const uint32_t a) const
        {
            if(a >= 0x140000 && a < 0x140800) return (*t.increment)[a - 0x140000];
            if(a >= DproRecip::base && a - DproRecip::base < DproRecip::count) return t.recip->word(a);
            if(a >= DproRows::base && a - DproRows::base < DproRows::count) return t.rows->word(a);
            return t.swave->x(a);
        }
        [[nodiscard]] int32_t y(const uint32_t a) const { return t.waves->y(a); }
    };

    // Every DPRO table of one source, built once and kept (MmRomSet::dpro): the original words or the FNA alternatives.
    struct DproSet
    {
        explicit DproSet(const TableSource source) : audio(source), filter(source), waves(source), kernel(source), rows(source), recip(source) {}
        DproAudio audio;
        DproFilterTable filter;
        DproWaveMemory waves;
        DproKernel kernel;
        DproRows rows;
        DproRecip recip;
    };
}
