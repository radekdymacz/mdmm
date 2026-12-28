#pragma once

#include "fnaTableSource.h"
#include "e12Own/e12OwnLayout.h"
#include "e12Own/e12OwnSample00.h"
#include "e12Own/e12OwnSample01.h"
#include "e12Own/e12OwnSample02.h"
#include "e12Own/e12OwnSample03.h"
#include "e12Own/e12OwnSample04.h"
#include "e12Own/e12OwnSample05.h"
#include "e12Own/e12OwnSample06.h"
#include "e12Own/e12OwnSample07.h"
#include "e12Own/e12OwnSample08.h"
#include "e12Own/e12OwnSample09.h"
#include "e12Own/e12OwnSample10.h"
#include "e12Own/e12OwnSample11.h"
#include "e12Own/e12OwnSample12.h"
#include "e12Own/e12OwnSample13.h"
#include "e12Own/e12OwnSample14.h"
#include "e12Own/e12OwnSample15.h"
#include "e12Own/e12OwnSample16.h"
#include "e12Own/e12OwnSample17.h"
#include "e12Own/e12OwnSample18.h"
#include "e12Own/e12OwnSample19.h"
#include "e12Own/e12OwnSample20.h"
#include "fnaOriginalSamples.h"
#include "romTables/e12Descriptors.h"
#include "romTables/e12FilterMapP.h"
#include "romTables/e12FilterMapQ.h"
#include "romTables/e12Interpolation.h"
#include "romTables/e12RsRatio.h"
#include "romTables/e12QOffsetS1.h"
#include "romTables/e12QOffsetS2.h"
#include "romTables/e12Sample00.h"
#include "romTables/e12Sample01.h"
#include "romTables/e12Sample02.h"
#include "romTables/e12Sample03.h"
#include "romTables/e12Sample05.h"
#include "romTables/e12Sample06.h"
#include "romTables/e12Sample09.h"
#include "romTables/e12Sample10.h"
#include "romTables/e12Sample11.h"
#include "romTables/e12Sample12.h"
#include "romTables/e12Sample13.h"
#include "romTables/e12Sample14.h"
#include "romTables/e12Sample15.h"
#include "romTables/e12Sample20.h"
#include "romTables/e12Sample04.h"
#include "romTables/e12Sample08.h"
#include "romTables/e12Sample16.h"
#include "romTables/e12Sample19.h"
#include "romTables/e12Sample07.h"
#include "romTables/e12Sample17.h"
#include "romTables/e12Sample18.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    // The sixteen E12 machines in the original id order (original ids 48..63). The product reserves one contiguous run of sixteen machine ids
    // for them (45..60); only the implemented machines have a MachineType enumerator (fnaEngine.h).
    enum class E12Kind : uint8_t { Bd, Sd, Ht, Lt, Cp, Rs, Cb, Ch, Oh, Rc, Cc, Br, Ta, Tr, Sh, Bc };
    inline constexpr size_t e12KindCount = 16;

    // The table data of the E12 family (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "Tables and samples"), from two sources:
    //
    //   Original  the words of the original data, compiled in from engine/romTables/ (owner decisions 2026-10-16 and, for the factory
    //             samples, 2026-10-17: match the original sound now, replace later; builds containing them are not releasable):
    //               interpolation  the 256-phase x 4-tap playback kernel (e12Interpolation.h, shared by all E12 machines)
    //               descriptors    the 21-entry sample descriptor table [start word address, length in 12-bit samples, 0] (e12Descriptors.h)
    //               samples        one factory sample per machine, packed two 12-bit codes per 24-bit word (e12SampleNN.h, NN = descriptor index)
    //               ratio          E12-RS's 128-word ratio table TB (e12RsRatio.h, CPU table $24bb90): the CPU writer's base-sample level
    //               filter         the resonant high-pass of the single-sample and the pair machines: two Q-offset index tables (e12QOffsetS1/S2.h, 128 words)
    //                              and two coefficient maps (e12FilterMapQ/P.h, 4,096 words, X:$140100 and X:$141100 on the DSP)
    //   Fna       FNA's own data, generated here without any original data:
    //               interpolation  the closed-form cubic B-spline kernel round(2^23 B3(t - c(e))) (886 of 1024 words equal, the rest one LSB lower)
    //               descriptors    the layout of the 21 slots (engine/e12Own/e12OwnLayout.h: the factory slots' start labels and lengths, so the START law
    //                              and the retrigger arithmetic are unchanged; layout parameters, no audio)
    //               samples        FNA's own 12-bit drum set (engine/e12Own/e12OwnSampleNN.h, 21 slots, 44.1 kHz, same word counts as the factory slots),
    //                              rendered offline by the tool fnaE12SampleRender from the recipes in engine/e12Own/recipes.json with the product's own
    //                              TRX, EFM and P-I voices (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "FNA's own sample set"); no original audio in them, available in every build variant
    //               ratio          the Gate Box level law round(65535 exp(9 (i / 127 - 1))), TB[0] = 0 (127 of 128 words equal, index 1 is 4 counts off)
    //               filter         the exact closed forms: Q offsets S1_i = round(ln(sqrt(1 - z_i^2)) / K), S2_i = round(ln(z_i) / K), z_i = 1 / (2 Q_i),
    //                              Q_i = 0.51 + 13.49 i / 127, K = ln(1000) / 2048 (all 128 words of both equal the original); maps
    //                              round(2^23 sqrt(1/2) cos x_i) and round(2^23 sqrt(1/2) exp(-x_i)), x_i = 2 pi 20 / 44100 1000^((i - 2048) / 2048)
    //                              (4,084 of 4,096 and 4,092 of 4,096 words equal the original, the other 16 are one LSB off)
    //
    // Adding the next E12 machine: add its e12SampleNN.h to scripts/fna-rom-tables.py, fill its row in original(), add its slot to
    // engine/e12Own/recipes.json (and e12OwnLayout.h) and copy it in generate(); the playback core (fnaE12Core.h) needs no change.
    // generate() allocates nothing (the samples live in one heap block that the constructor allocates, so the object stays small).
    class E12FnaTables
    {
    public:
        static constexpr size_t interpolationLength = 1024;   // 256 phases x 4 taps
        static constexpr size_t sampleKinds = 21;             // descriptor entries
        static constexpr size_t descriptorWordCount = 3 * sampleKinds;
        static constexpr uint32_t paddingWords = 153;         // the all-zero record that follows every factory sample
        static constexpr size_t bdSampleIndex = 7;            // the descriptor of the E12-BD kick
        static constexpr size_t bdSampleWords = 5500;
        static constexpr size_t htSampleIndex = 17, ltSampleIndex = 18, cpSampleIndex = 1;   // the descriptors of the E12-HT, LT and CP samples
        static constexpr size_t htSampleWords = 5940, ltSampleWords = 6997, cpSampleWords = 3980;
        static constexpr size_t cbSampleIndex = 2, chSampleIndex = 4, ohSampleIndex = 8;   // the descriptors of the E12-CB, CH and OH samples
        static constexpr size_t cbSampleWords = 2916, chSampleWords = 6104, ohSampleWords = 16249;
        static constexpr size_t ccSampleIndex = 3, taSampleIndex = 16, trSampleIndex = 19;   // the descriptors of the E12-CC, TA and TR samples
        static constexpr size_t ccSampleWords = 28643, taSampleWords = 3942, trSampleWords = 21875;
        // The pair machines' samples (descriptors 9, 10, 11, 12, 15; each machine plays a base and a second sample at one position): sample 12 is the base of both E12-SD and E12-RS.
        static constexpr size_t sample09Index = 9, sample10Index = 10, sample11Index = 11, sample12Index = 12, sample15Index = 15;
        static constexpr size_t sample09Words = 27150, sample10Words = 26521, sample11Words = 2284, sample12Words = 16438, sample15Words = 7601;
        // The last three pair machines (E12-BR: descriptors 0 second and 20 base; E12-SH: 13 second and 14 base; E12-BC: 5 second and 6 base).
        static constexpr size_t sample00Index = 0, sample05Index = 5, sample06Index = 6, sample13Index = 13, sample14Index = 14, sample20Index = 20;
        static constexpr size_t sample00Words = 4199, sample05Words = 1241, sample06Words = 1601, sample13Words = 1112, sample14Words = 2039, sample20Words = 6259;
        static constexpr size_t filterMapLength = 4096, filterOffsetLength = 128, rsRatioLength = 128;
        // The offsets of the FNA samples in the one storage block (cumulative, in the order of the words constants).
        static constexpr size_t bdSampleOffset = 0, htSampleOffset = bdSampleOffset + bdSampleWords, ltSampleOffset = htSampleOffset + htSampleWords,
            cpSampleOffset = ltSampleOffset + ltSampleWords, cbSampleOffset = cpSampleOffset + cpSampleWords, chSampleOffset = cbSampleOffset + cbSampleWords,
            ohSampleOffset = chSampleOffset + chSampleWords, ccSampleOffset = ohSampleOffset + ohSampleWords, taSampleOffset = ccSampleOffset + ccSampleWords,
            trSampleOffset = taSampleOffset + taSampleWords, sample09Offset = trSampleOffset + trSampleWords, sample10Offset = sample09Offset + sample09Words,
            sample11Offset = sample10Offset + sample10Words, sample12Offset = sample11Offset + sample11Words, sample15Offset = sample12Offset + sample12Words,
            sample00Offset = sample15Offset + sample15Words, sample05Offset = sample00Offset + sample00Words, sample06Offset = sample05Offset + sample05Words,
            sample13Offset = sample06Offset + sample06Words, sample14Offset = sample13Offset + sample13Words, sample20Offset = sample14Offset + sample14Words,
            totalSampleWords = sample20Offset + sample20Words;

        // The descriptor (sample) index of a single-sample machine; the pair machines read two samples and are not listed here.
        static constexpr size_t singleSampleIndex(const E12Kind kind)
        {
            switch(kind)
            {
            case E12Kind::Ht: return htSampleIndex;
            case E12Kind::Lt: return ltSampleIndex;
            case E12Kind::Cp: return cpSampleIndex;
            case E12Kind::Cb: return cbSampleIndex;
            case E12Kind::Ch: return chSampleIndex;
            case E12Kind::Oh: return ohSampleIndex;
            case E12Kind::Cc: return ccSampleIndex;
            case E12Kind::Ta: return taSampleIndex;
            case E12Kind::Tr: return trSampleIndex;
            default: return sampleKinds;
            }
        }

        // The descriptor indices of a pair machine's two samples: the second (descriptor y24/y23 of the voice record) and the base (y12/y13). A kind that
        // is not a pair machine (or whose samples are not in the bank yet) names `sampleKinds` for both.
        struct PairSamples { size_t second, base; };
        static constexpr PairSamples pairSamples(const E12Kind kind)
        {
            switch(kind)
            {
            case E12Kind::Sd: return {sample15Index, sample12Index};
            case E12Kind::Rs: return {sample11Index, sample12Index};
            case E12Kind::Rc: return {sample10Index, sample09Index};
            case E12Kind::Br: return {sample00Index, sample20Index};
            case E12Kind::Sh: return {sample13Index, sample14Index};
            case E12Kind::Bc: return {sample05Index, sample06Index};
            default: return {sampleKinds, sampleKinds};
            }
        }

        // One sample bank entry: the DSP word address of its first word (the descriptor's start label), the words, how many. Reads from
        // wordCount to wordCount + paddingWords are zero (the original's padding record); reads anywhere else are outside the bank.
        struct SampleRef
        {
            uint32_t start = 0;
            const int32_t* words = nullptr;
            uint32_t wordCount = 0;
        };
        struct View
        {
            const int32_t* interpolation = nullptr;
            const int32_t* descriptors = nullptr;
            // The resonant high-pass of the single-sample machines: Q offsets (128 words each) and the coefficient maps (4,096 words each).
            const int32_t* filterOffset1 = nullptr;
            const int32_t* filterOffset2 = nullptr;
            const int32_t* filterMapQ = nullptr;
            const int32_t* filterMapP = nullptr;
            // E12-RS's ratio table TB (128 words): the level of its base sample against the fourth knob.
            const int32_t* rsRatio = nullptr;
            std::array<SampleRef, sampleKinds> samples{};
            [[nodiscard]] bool valid() const { return interpolation && descriptors; }
            [[nodiscard]] bool filterValid() const { return filterOffset1 && filterOffset2 && filterMapQ && filterMapP; }
            [[nodiscard]] bool ratioValid() const { return rsRatio != nullptr; }
            // The word at a DSP word address; `known` is false when the address lies in no sample of the bank (the value is then zero).
            [[nodiscard]] int32_t word(uint32_t address, bool& known) const
            {
                for(const auto& s : samples)
                {
                    if(!s.words || address < s.start) continue;
                    const uint32_t offset = address - s.start;
                    if(offset < s.wordCount) { known = true; return s.words[offset]; }
                    if(offset < s.wordCount + paddingWords) { known = true; return 0; }
                }
                known = false;
                return 0;
            }
        };

        static View original()
        {
            View v;
            v.interpolation = romTables::e12Interpolation.data();
            v.descriptors = romTables::e12Descriptors.data();
            v.filterOffset1 = romTables::e12QOffsetS1.data();
            v.filterOffset2 = romTables::e12QOffsetS2.data();
            v.filterMapQ = romTables::e12FilterMapQ.data();
            v.filterMapP = romTables::e12FilterMapP.data();
            v.rsRatio = romTables::e12RsRatio.data();
            v.samples[bdSampleIndex] = {startOf(v.descriptors, bdSampleIndex), romTables::e12Sample07.data(), uint32_t(bdSampleWords)};
            v.samples[htSampleIndex] = {startOf(v.descriptors, htSampleIndex), romTables::e12Sample17.data(), uint32_t(htSampleWords)};
            v.samples[ltSampleIndex] = {startOf(v.descriptors, ltSampleIndex), romTables::e12Sample18.data(), uint32_t(ltSampleWords)};
            v.samples[cpSampleIndex] = {startOf(v.descriptors, cpSampleIndex), romTables::e12Sample01.data(), uint32_t(cpSampleWords)};
            v.samples[cbSampleIndex] = {startOf(v.descriptors, cbSampleIndex), romTables::e12Sample02.data(), uint32_t(cbSampleWords)};
            v.samples[chSampleIndex] = {startOf(v.descriptors, chSampleIndex), romTables::e12Sample04.data(), uint32_t(chSampleWords)};
            v.samples[ohSampleIndex] = {startOf(v.descriptors, ohSampleIndex), romTables::e12Sample08.data(), uint32_t(ohSampleWords)};
            v.samples[ccSampleIndex] = {startOf(v.descriptors, ccSampleIndex), romTables::e12Sample03.data(), uint32_t(ccSampleWords)};
            v.samples[taSampleIndex] = {startOf(v.descriptors, taSampleIndex), romTables::e12Sample16.data(), uint32_t(taSampleWords)};
            v.samples[trSampleIndex] = {startOf(v.descriptors, trSampleIndex), romTables::e12Sample19.data(), uint32_t(trSampleWords)};
            v.samples[sample09Index] = {startOf(v.descriptors, sample09Index), romTables::e12Sample09.data(), uint32_t(sample09Words)};
            v.samples[sample10Index] = {startOf(v.descriptors, sample10Index), romTables::e12Sample10.data(), uint32_t(sample10Words)};
            v.samples[sample11Index] = {startOf(v.descriptors, sample11Index), romTables::e12Sample11.data(), uint32_t(sample11Words)};
            v.samples[sample12Index] = {startOf(v.descriptors, sample12Index), romTables::e12Sample12.data(), uint32_t(sample12Words)};
            v.samples[sample15Index] = {startOf(v.descriptors, sample15Index), romTables::e12Sample15.data(), uint32_t(sample15Words)};
            v.samples[sample00Index] = {startOf(v.descriptors, sample00Index), romTables::e12Sample00.data(), uint32_t(sample00Words)};
            v.samples[sample05Index] = {startOf(v.descriptors, sample05Index), romTables::e12Sample05.data(), uint32_t(sample05Words)};
            v.samples[sample06Index] = {startOf(v.descriptors, sample06Index), romTables::e12Sample06.data(), uint32_t(sample06Words)};
            v.samples[sample13Index] = {startOf(v.descriptors, sample13Index), romTables::e12Sample13.data(), uint32_t(sample13Words)};
            v.samples[sample14Index] = {startOf(v.descriptors, sample14Index), romTables::e12Sample14.data(), uint32_t(sample14Words)};
            v.samples[sample20Index] = {startOf(v.descriptors, sample20Index), romTables::e12Sample20.data(), uint32_t(sample20Words)};
            return v;
        }
        void generate()
        {
            for(size_t e = 0; e < 256; ++e)
                for(size_t t = 0; t < 4; ++t)
                {
                    const double centre = e < 128 ? 1.5 + double(e) / 256.0 : 1.0 + double(e - 128) / 256.0;
                    m_interpolation[4 * e + t] = int32_t(std::floor(8388608.0 * cubicBSpline(double(t) - centre) + 0.5));
                }
            // The sample bank: FNA's own 12-bit set (engine/e12Own/, rendered by fnaE12SampleRender from engine/e12Own/recipes.json, docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review))
            // and its layout (e12OwnLayout.h: the slots' start labels and lengths). No original data is read here.
            for(size_t i = 0; i < descriptorWordCount; ++i) m_descriptors[i] = e12own::layout[i];
            copyOwn(bdSampleOffset, e12own::sample07); copyOwn(htSampleOffset, e12own::sample17); copyOwn(ltSampleOffset, e12own::sample18);
            copyOwn(cpSampleOffset, e12own::sample01); copyOwn(cbSampleOffset, e12own::sample02); copyOwn(chSampleOffset, e12own::sample04);
            copyOwn(ohSampleOffset, e12own::sample08); copyOwn(ccSampleOffset, e12own::sample03); copyOwn(taSampleOffset, e12own::sample16);
            copyOwn(trSampleOffset, e12own::sample19); copyOwn(sample09Offset, e12own::sample09); copyOwn(sample10Offset, e12own::sample10);
            copyOwn(sample11Offset, e12own::sample11); copyOwn(sample12Offset, e12own::sample12); copyOwn(sample15Offset, e12own::sample15);
            copyOwn(sample00Offset, e12own::sample00); copyOwn(sample05Offset, e12own::sample05); copyOwn(sample06Offset, e12own::sample06);
            copyOwn(sample13Offset, e12own::sample13); copyOwn(sample14Offset, e12own::sample14); copyOwn(sample20Offset, e12own::sample20);
            // A build with the original recordings (fnaOriginalSamples.h) plays those in the same slots.
            constexpr std::array<std::array<size_t, 2>, sampleKinds> slots{{{sample00Offset, sample00Words}, {cpSampleOffset, cpSampleWords},
                {cbSampleOffset, cbSampleWords}, {ccSampleOffset, ccSampleWords}, {chSampleOffset, chSampleWords}, {sample05Offset, sample05Words},
                {sample06Offset, sample06Words}, {bdSampleOffset, bdSampleWords}, {ohSampleOffset, ohSampleWords}, {sample09Offset, sample09Words},
                {sample10Offset, sample10Words}, {sample11Offset, sample11Words}, {sample12Offset, sample12Words}, {sample13Offset, sample13Words},
                {sample14Offset, sample14Words}, {sample15Offset, sample15Words}, {taSampleOffset, taSampleWords}, {htSampleOffset, htSampleWords},
                {ltSampleOffset, ltSampleWords}, {trSampleOffset, trSampleWords}, {sample20Offset, sample20Words}}};
            const auto& recorded = originalSamples().e12;
            for(size_t i = 0; i < sampleKinds; ++i)
                if(recorded[i].is(slots[i][1])) std::copy_n(recorded[i].words, slots[i][1], sampleStorage(slots[i][0]));
            generateFilter();
            generateRsRatio();
        }
        [[nodiscard]] View fna() const
        {
            View v;
            v.interpolation = m_interpolation.data();
            v.descriptors = m_descriptors.data();
            v.filterOffset1 = m_filterOffset1.data();
            v.filterOffset2 = m_filterOffset2.data();
            v.filterMapQ = m_filterMapQ.data();
            v.filterMapP = m_filterMapP.data();
            v.rsRatio = m_rsRatio.data();
            v.samples[bdSampleIndex] = {startOf(m_descriptors.data(), bdSampleIndex), sampleStorage(bdSampleOffset), uint32_t(bdSampleWords)};
            v.samples[htSampleIndex] = {startOf(m_descriptors.data(), htSampleIndex), sampleStorage(htSampleOffset), uint32_t(htSampleWords)};
            v.samples[ltSampleIndex] = {startOf(m_descriptors.data(), ltSampleIndex), sampleStorage(ltSampleOffset), uint32_t(ltSampleWords)};
            v.samples[cpSampleIndex] = {startOf(m_descriptors.data(), cpSampleIndex), sampleStorage(cpSampleOffset), uint32_t(cpSampleWords)};
            v.samples[cbSampleIndex] = {startOf(m_descriptors.data(), cbSampleIndex), sampleStorage(cbSampleOffset), uint32_t(cbSampleWords)};
            v.samples[chSampleIndex] = {startOf(m_descriptors.data(), chSampleIndex), sampleStorage(chSampleOffset), uint32_t(chSampleWords)};
            v.samples[ohSampleIndex] = {startOf(m_descriptors.data(), ohSampleIndex), sampleStorage(ohSampleOffset), uint32_t(ohSampleWords)};
            v.samples[ccSampleIndex] = {startOf(m_descriptors.data(), ccSampleIndex), sampleStorage(ccSampleOffset), uint32_t(ccSampleWords)};
            v.samples[taSampleIndex] = {startOf(m_descriptors.data(), taSampleIndex), sampleStorage(taSampleOffset), uint32_t(taSampleWords)};
            v.samples[trSampleIndex] = {startOf(m_descriptors.data(), trSampleIndex), sampleStorage(trSampleOffset), uint32_t(trSampleWords)};
            v.samples[sample09Index] = {startOf(m_descriptors.data(), sample09Index), sampleStorage(sample09Offset), uint32_t(sample09Words)};
            v.samples[sample10Index] = {startOf(m_descriptors.data(), sample10Index), sampleStorage(sample10Offset), uint32_t(sample10Words)};
            v.samples[sample11Index] = {startOf(m_descriptors.data(), sample11Index), sampleStorage(sample11Offset), uint32_t(sample11Words)};
            v.samples[sample12Index] = {startOf(m_descriptors.data(), sample12Index), sampleStorage(sample12Offset), uint32_t(sample12Words)};
            v.samples[sample15Index] = {startOf(m_descriptors.data(), sample15Index), sampleStorage(sample15Offset), uint32_t(sample15Words)};
            v.samples[sample00Index] = {startOf(m_descriptors.data(), sample00Index), sampleStorage(sample00Offset), uint32_t(sample00Words)};
            v.samples[sample05Index] = {startOf(m_descriptors.data(), sample05Index), sampleStorage(sample05Offset), uint32_t(sample05Words)};
            v.samples[sample06Index] = {startOf(m_descriptors.data(), sample06Index), sampleStorage(sample06Offset), uint32_t(sample06Words)};
            v.samples[sample13Index] = {startOf(m_descriptors.data(), sample13Index), sampleStorage(sample13Offset), uint32_t(sample13Words)};
            v.samples[sample14Index] = {startOf(m_descriptors.data(), sample14Index), sampleStorage(sample14Offset), uint32_t(sample14Words)};
            v.samples[sample20Index] = {startOf(m_descriptors.data(), sample20Index), sampleStorage(sample20Offset), uint32_t(sample20Words)};
            return v;
        }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // The tables a default control set or a host uses without an engine at hand.
        static View defaultView() { if constexpr(romTablesCompiled) return original(); else return generatedTables<E12FnaTables>().fna(); }

    private:
        static uint32_t startOf(const int32_t* descriptors, size_t index) { return uint32_t(descriptors[3 * index]) & 0xffffff; }
        // The uniform cubic B-spline: (2/3 - x^2 + |x|^3/2) inside |x| < 1, (2 - |x|)^3 / 6 up to |x| < 2.
        static double cubicBSpline(double x)
        {
            x = x < 0.0 ? -x : x;
            if(x >= 2.0) return 0.0;
            if(x >= 1.0) { const double y = 2.0 - x; return y * y * y / 6.0; }
            return 2.0 / 3.0 - x * x + x * x * x / 2.0;
        }
        template<size_t N> void copyOwn(const size_t offset, const std::array<int32_t, N>& words)
        { for(size_t i = 0; i < N; ++i) sampleStorage(offset)[i] = words[i]; }
        // The exact closed forms of the filter tables (see the class comment).
        // E12-RS's ratio table is the Gate Box level map (the same CPU table, $24bb90): round(65535 exp(9 (i / 127 - 1))), TB[0] = 0. 127 of the 128 words
        // equal the original; index 1 is the one word the original does not explain (5, the law gives 9).
        void generateRsRatio()
        {
            m_rsRatio[0] = 0;
            for(size_t i = 1; i < rsRatioLength; ++i) m_rsRatio[i] = int32_t(std::floor(65535.0 * std::exp(9.0 * (double(i) / 127.0 - 1.0)) + 0.5));
        }
        void generateFilter()
        {
            constexpr double pi = 3.14159265358979323846, k = 6.907755278982137 / 2048.0;   // K = ln(1000) / 2048
            for(size_t i = 0; i < filterOffsetLength; ++i)
            {
                const double q = 0.51 + 13.49 * double(i) / 127.0, zeta = 1.0 / (2.0 * q);
                m_filterOffset1[i] = int32_t(std::floor(std::log(std::sqrt(1.0 - zeta * zeta)) / k + 0.5));
                m_filterOffset2[i] = int32_t(std::floor(std::log(zeta) / k + 0.5));
            }
            const double root = std::sqrt(0.5);
            for(size_t i = 0; i < filterMapLength; ++i)
            {
                const double x = 2.0 * pi * 20.0 / 44100.0 * std::pow(1000.0, (double(i) - 2048.0) / 2048.0);
                m_filterMapQ[i] = int32_t(std::floor(8388608.0 * root * std::cos(x) + 0.5));
                m_filterMapP[i] = int32_t(std::floor(8388608.0 * root * std::exp(-x) + 0.5));
            }
        }

        std::array<int32_t, interpolationLength> m_interpolation{};
        std::array<int32_t, descriptorWordCount> m_descriptors{};
        // All FNA samples live in one heap block (about 0.5 MB, allocated at construction, never in generate()), so the table object
        // itself stays small wherever it is embedded (the engine, a test's stack) however many samples are added.
        [[nodiscard]] int32_t* sampleStorage(const size_t offset) { return m_samples.data() + offset; }
        [[nodiscard]] const int32_t* sampleStorage(const size_t offset) const { return m_samples.data() + offset; }
        std::vector<int32_t> m_samples = std::vector<int32_t>(totalSampleWords);
        std::array<int32_t, filterOffsetLength> m_filterOffset1{}, m_filterOffset2{};
        std::array<int32_t, filterMapLength> m_filterMapQ{}, m_filterMapP{};
        std::array<int32_t, rsRatioLength> m_rsRatio{};
    };
}
