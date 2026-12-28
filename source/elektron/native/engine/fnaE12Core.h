#pragma once

#include "fnaE12Tables.h"
#include "fnaMdVoiceFloat.h"
#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::e12play
{
    // The shared playback core of the E12 machines (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "Shared playback core"), written from the arithmetic specified there: words of
    // 24 bits, accumulators of 56 bits held in an int64, a data limiter wherever an accumulator is moved into a word. Per 32-sample block and
    // track it reads and rewrites one record of 35 words (the original's Y-memory voice record, offsets in `at`), and renders
    //   a step per output sample from the pitch word and the pitch-bend envelope (24.24 fixed point, clamped to 0..4 samples),
    //   32 read positions and interpolation-table addresses from the 24.24 position accumulator,
    //   the position advance with the end-of-sample wrap and the retrigger timer that re-bases the positions,
    //   the unpacking of 68 packed words (two 12-bit codes each, used linearly) into a ring of 136 samples,
    //   a four-tap FIR per output sample from that ring and the table.
    // What differs between the E12 machines is the `Rule` (a policy type) and the stages around the core (gains, filters). A Rule names the few
    // constants and conventions that differ: `BdRule` (the kick: unsigned phase, envelope scaled by 16, the short-interval retrigger tail) and
    // `SingleRule` (the single-sample machines HT LT CP CB CH OH CC TA TR: signed phase against the table centred at 0x147400, plain envelope,
    // the timer always cleared by a retrigger).
    inline constexpr size_t recordWords = 0x23;
    using Record = std::array<int32_t, recordWords>;

    // Offsets in the voice record (hexadecimal in the review record; `repeat` and `interval` are the writer's y9 and y10 outputs).
    namespace at
    {
        inline constexpr size_t pitch = 0x01, gainCoefficient = 0x03, snapStart = 0x04, snapCoefficient = 0x05, start = 0x06, lengthScale = 0x07,
            bend = 0x08, repeat = 0x09, interval = 0x0a, repeatCount = 0x0e, descriptor = 0x0f, positionInt = 0x10, positionFrac = 0x11,
            sampleStart = 0x12, sampleLength = 0x13, descriptorThird = 0x14, envelope = 0x15, limit = 0x1c, timer = 0x1e, timerCount = 0x1f,
            snapState = 0x20, latchedSnap = 0x21, blockCounter = 0x22;
    }

    inline constexpr size_t blockLength = 32, ringLength = 136, unpackWords = 68;

    // What a block touched outside the specified domain. The record is exact in every case; the flags say that an output sample used a value the
    // original takes from memory the product does not model (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "Open differences"), where the product reads zero.
    struct BlockNotes
    {
        bool wrapped = false;         // the position reached the end of the sample and wrapped to its length
        bool retriggered = false;     // the retrigger timer fired
        bool outsideBank = false;     // a packed word was read from an address outside every sample and its padding
        bool staleRing = false;       // a FIR tap addressed a ring index of 136 or more (the original reads stale scratch there)
        bool negativeRing = false;    // a FIR tap addressed a negative ring index (the original's emulator reads the unmapped top of memory: 0)
        bool outsideFilter = false;   // the resonant high-pass addressed a Q offset or a map entry outside its table (the writer cannot produce it; read as zero)
    };

    // Block-local working storage (not state).
    struct Scratch
    {
        std::array<int32_t, blockLength> position{};   // integer read position of every output sample, relative to the block base
        std::array<uint16_t, blockLength> table{};     // word offset into the interpolation table of every output sample (a multiple of 4)
        std::array<int32_t, ringLength> ring{};        // the unpacked samples, index 0 = the sample at the block base
        int32_t base = 0;                              // the absolute sample position of ring index 0
    };

    inline int64_t wrap56(int64_t v) { return int64_t(uint64_t(v) << 8) >> 8; }
    inline int32_t asWord(int64_t v) { return trxArith::wrap24(v); }

    // The policy of one E12 machine's use of the core.
    //   envelopeShift     the pitch-bend envelope is multiplied by 2^envelopeShift before it scales the bend depth
    //   unsignedPhase     the table phase is the unsigned fraction (BD) or the signed fraction (the table address is then offset by half the table)
    //   intervalTail      a fired retrigger whose interval is below 32 samples keeps the remainder in the timer and clears the positions before it (BD);
    //                     otherwise the timer is always cleared (the single-sample render: the original's tail is dead code there)
    struct BdRule
    {
        static constexpr int envelopeShift = 4;
        static constexpr bool unsignedPhase = true;
        static constexpr bool intervalTail = true;
    };
    struct SingleRule
    {
        static constexpr int envelopeShift = 0;
        static constexpr bool unsignedPhase = false;
        static constexpr bool intervalTail = false;
    };

    // The pair machines (SD RS RC BR SH BC): the signed-phase, plain-envelope render of the single-sample machines, but with the kick's retrigger tail
    // (an interval below 32 samples keeps the remainder in the timer and clears the positions before it).
    struct PairRule
    {
        static constexpr int envelopeShift = 0;
        static constexpr bool unsignedPhase = false;
        static constexpr bool intervalTail = true;
    };

    // length limit of the block: floor(2 * lengthScale * length / 2^24), limited
    inline void setLimit(Record& r) { r[at::limit] = trxArith::lim(trxArith::mpy(r[at::lengthScale], r[at::sampleLength])); }

    // Step per output sample in 24.24 fixed point, clamped to [0, 4].
    template<class Rule>
    inline int64_t step(const Record& r)
    {
        using namespace trxArith;
        const int32_t scaled = lim(up24(r[at::envelope]) * (int64_t(1) << Rule::envelopeShift));
        const int32_t depth = lim(mpy(scaled, r[at::bend]));
        const int64_t shift = mpy(depth, r[at::pitch]) >> 24;
        int64_t b = wrap56(((int64_t(r[at::pitch]) & 0xffffff) + shift) * 8);
        if(b > (int64_t(4) << 24)) b = int64_t(4) << 24;
        if(b < 0) b = 0;
        return b;
    }

    // Positions and table addresses of the 32 outputs, the position advance with the wrap, and the retrigger. Rewrites the position, the timer
    // words and the base; fills scratch.position, scratch.table and scratch.base.
    template<class Rule>
    inline void layout(Record& r, const int64_t stepSize, Scratch& s, BlockNotes& notes)
    {
        using namespace trxArith;
        int64_t a = int64_t(r[at::positionFrac]) & 0xffffff;
        for(size_t i = 0; i < blockLength; ++i)
        {
            s.position[i] = asWord(a >> 24);
            if constexpr(Rule::unsignedPhase) s.table[i] = uint16_t(((a & 0xffffff) >> 14) & ~int64_t(3));
            else s.table[i] = uint16_t((((int64_t(asWord(a & 0xffffff)) >> 14) & ~int64_t(3)) + 512));   // signed fraction -512..508, centred in the 1,024 words
            a = wrap56(a + stepSize);
        }
        int32_t base = r[at::positionInt];
        a = wrap56(a + up24(base));
        if(wrap56(a - up24(r[at::limit])) >= 0) { a = up24(r[at::sampleLength]); notes.wrapped = true; }
        r[at::positionFrac] = asWord(a & 0xffffff);
        r[at::positionInt] = asWord(a >> 24);

        // retrigger timer: advances by 32 per block; fires when it has reached the interval and the repeat count is not used up
        int64_t timer = wrap56(up24(r[at::timer]) + up24(0x20));
        const int64_t interval = up24(r[at::interval]);
        bool store = true;
        if(wrap56(timer - interval) >= 0)
        {
            const int64_t count = wrap56(up24(r[at::timerCount]) + up24(1));
            if(wrap56(count - up24(r[at::repeatCount])) >= 0) store = false;   // the count is used up: the timer is not stored
            else
            {
                notes.retriggered = true;
                r[at::timerCount] = lim(count);
                const int32_t late = asWord((wrap56(timer - interval) >> 24) & 0x1f);          // how far into the block the interval ended
                const size_t first = size_t(0x1f - late);                                      // the output whose position becomes the new base
                const int64_t restart = mpy(r[at::sampleLength], r[at::start]);
                base = lim(wrap56(restart + up24(s.position[first])));
                r[at::positionInt] = base;
                for(int32_t k = 0; k < late; ++k) s.position[first + size_t(k)] = lim(wrap56(up24(s.position[first + size_t(k)]) - up24(base)));
                timer = 0;
                if constexpr(Rule::intervalTail) if(r[at::interval] - 0x20 < 0)
                {
                    timer = up24(late);
                    for(int32_t k = 0; k < 0x20 - late; ++k) s.position[size_t(k)] = 0;
                }
            }
        }
        if(store) r[at::timer] = lim(timer);
        s.base = base;
    }

    // The 68 packed words from the base into the ring: sample 2j is the whole word j (its low 12 bits carry the next code), sample 2j+1 is the
    // word shifted up by 12 bits. The ring starts at the base sample (an odd base starts on the second sample of a word).
    inline void unpackAt(const int32_t sampleStart, const int32_t base, const E12FnaTables::View& tables, std::array<int32_t, ringLength>& ring, BlockNotes& notes)
    {
        const int64_t first = int64_t(base >> 1) + sampleStart;
        const bool odd = (base & 1) != 0;
        std::array<int32_t, 2 * unpackWords> stream{};
        for(size_t j = 0; j < unpackWords; ++j)
        {
            bool known = false;
            const int32_t w = tables.word(uint32_t(first + int64_t(j)) & 0xffffff, known);
            notes.outsideBank = notes.outsideBank || !known;
            stream[2 * j] = w;
            stream[2 * j + 1] = asWord(int64_t(uint64_t(int64_t(w)) << 12));
        }
        if(!odd) { for(size_t i = 0; i < ringLength; ++i) ring[i] = stream[i]; }
        else
        {
            ring[ringLength - 1] = stream[0];
            for(size_t i = 0; i + 1 < ringLength; ++i) ring[i] = stream[i + 1];
        }
    }
    inline void unpack(const Record& r, const E12FnaTables::View& tables, Scratch& s, BlockNotes& notes) { unpackAt(r[at::sampleStart], s.base, tables, s.ring, notes); }

    // The interpolated sample of output k: four taps of the ring from its position against the four table words of its phase, limited. Output 0
    // always reads from ring index 0.
    inline int32_t fir(const Scratch& s, const E12FnaTables::View& tables, size_t k, BlockNotes& notes)
    {
        using namespace trxArith;
        const int64_t p = k == 0 ? 0 : s.position[k];
        int64_t acc = 0;
        for(int64_t t = 0; t < 4; ++t)
        {
            const int64_t index = p + t;
            int32_t sample = 0;
            if(index < 0) notes.negativeRing = true;
            else if(index >= int64_t(ringLength)) notes.staleRing = true;
            else sample = s.ring[size_t(index)];
            acc += mpy(sample, tables.interpolation[s.table[k] + size_t(t)]);
        }
        return lim(acc);
    }

    // ---- The float render (mdvoice::VoicePath::Float, the product path; the integer functions above stay the oracle) ----
    // The control path of a block (step, layout, positions, table addresses, retrigger, the envelope words) is the integer code above, unchanged: it is
    // per block and cheap and the record stays exact. Only the audio is float: the unpacked ring, the four-tap FIR and what follows. A word is the float
    // word / 2^23; the product of two words is a plain product. The packed words are read once from the sample region (not 68 times through the bank
    // search), the ring is converted once, and the table words are converted on the fly (four taps).
    struct FloatRing { alignas(16) std::array<float, ringLength> v{}; };

    // unpackAt into floats: the same ring (the same words, the same stream order), the `known` notes kept on the slow path.
    inline void unpackFloat(const int32_t sampleStart, const int32_t base, const E12FnaTables::View& tables, FloatRing& out, BlockNotes& notes)
    {
        const uint32_t first = uint32_t(int64_t(base >> 1) + sampleStart) & 0xffffff;
        const bool odd = (base & 1) != 0;
        // The 68 words lie in one region (its samples, then the zero padding that follows them: the voice parks there once the sample has ended); any
        // other span (it crosses regions or leaves the bank) takes the slow, noting path.
        const E12FnaTables::SampleRef* region = nullptr;
        for(const auto& r : tables.samples)
            if(r.words && first >= r.start && first - r.start + unpackWords <= r.wordCount + E12FnaTables::paddingWords) { region = &r; break; }
        if(!region)
        {
            std::array<int32_t, ringLength> ring{};
            unpackAt(sampleStart, base, tables, ring, notes);
            for(size_t i = 0; i < ringLength; ++i) out.v[i] = float(ring[i]);
            return;
        }
        const uint32_t offset = first - region->start;
        const size_t inside = offset >= region->wordCount ? 0 : std::min<size_t>(unpackWords, region->wordCount - offset);
        alignas(16) float stream[2 * unpackWords];
        for(size_t j = 0; j < unpackWords; ++j)
        {
            const int32_t w = j < inside ? region->words[offset + j] : 0;
            stream[2 * j] = float(w);
            stream[2 * j + 1] = float(int32_t(uint32_t(w) << 20) >> 8);   // the word shifted up by 12 bits, wrapped to 24 bits
        }
        if(!odd) { for(size_t i = 0; i < ringLength; ++i) out.v[i] = stream[i]; }
        else
        {
            out.v[ringLength - 1] = stream[0];
            for(size_t i = 0; i + 1 < ringLength; ++i) out.v[i] = stream[i + 1];
        }
    }

    // firFloat: the interpolated sample of each output (the ring in word units against the table words), in the float scale (1.0 = full scale), limited.
    // The notes (a tap outside the ring) are kept as in the integer path.
    constexpr float firScale = 1.0f / (8388608.0f * 8388608.0f);
    inline void firFloat(const Scratch& s, const float* __restrict ring, const E12FnaTables::View& tables, float* __restrict out, BlockNotes& notes)
    {
        const int32_t* __restrict coef = tables.interpolation;
        for(size_t k = 0; k < blockLength; ++k)
        {
            const int64_t p = k == 0 ? 0 : s.position[k];
            const int32_t* c = coef + s.table[k];
            float acc;
            if(p >= 0 && p + 3 < int64_t(ringLength))
                acc = ring[p] * float(c[0]) + ring[p + 1] * float(c[1]) + ring[p + 2] * float(c[2]) + ring[p + 3] * float(c[3]);
            else
            {
                acc = 0.0f;
                for(int64_t t = 0; t < 4; ++t)
                {
                    const int64_t index = p + t;
                    if(index < 0) notes.negativeRing = true;
                    else if(index >= int64_t(ringLength)) notes.staleRing = true;
                    else acc += ring[index] * float(c[t]);
                }
            }
            out[k] = mdvoice::sat(acc * firScale);
        }
    }
}
