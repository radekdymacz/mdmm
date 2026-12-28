#pragma once

#include "fnaMdSampleRecorder.h"
#include "fnaMdSamplePlayer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    // ---- PCM import: user audio -> the player's packed 12-bit format -------------------------------------------------
    namespace mdSampleImport
    {
        constexpr double nativeRate = 44100.0;
        constexpr int32_t nativeRateScale = 0x40000;     // w3 of a 44.1 kHz sample
        constexpr double minimumRate = 1000.0;

        // The player's rate scale for a sample rate: 2^18 * fs / 44100, rounded down to a multiple of 256 (the form the
        // original's catalogue uses: 32 kHz -> 0x2e700, 22.05 kHz -> 0x20000, 11.025 kHz -> 0x10000). Rates above 44.1 kHz
        // are resampled to 44.1 kHz first (the widest interpolation ring is four source samples per output sample at the
        // native scale), so the scale never exceeds 0x40000.
        inline int32_t rateScale(const double rate)
        {
            const double exact = 262144.0 * std::min(rate, nativeRate) / nativeRate;
            return std::max(int32_t(256), int32_t(std::floor(exact / 256.0)) * 256);
        }

        // 16-bit PCM -> two 12-bit codes per 24-bit word through the law table T. An odd length ends with the pad code
        // 0x7ff in the low half. Writes (length + 1) / 2 words.
        inline void packPcm16(const uint16_t* law, const int16_t* pcm, const size_t length, uint32_t* words)
        {
            const auto code = [&](size_t i) -> uint32_t { return i < length ? law[uint16_t(pcm[i])] : 0x7ffu; };
            for(size_t i = 0; i < length; i += 2) words[i / 2] = (code(i) << 12) | code(i + 1);
        }

        inline int16_t toPcm16(const float v)
        {
            const float scaled = std::nearbyint(v * 32768.0f);
            return int16_t(scaled > 32767.0f ? 32767 : scaled < -32768.0f ? -32768 : scaled);
        }

        // Band-limited rate conversion to 44.1 kHz (Hann-windowed sinc, 16 taps per side), only for sources above 44.1 kHz.
        inline std::vector<float> resampleDown(const float* pcm, const size_t frames, const double rate)
        {
            const double ratio = rate / nativeRate;                     // source samples per output sample (> 1)
            const size_t outFrames = size_t(std::floor(double(frames) * nativeRate / rate + 1e-6));
            std::vector<float> out(outFrames);
            const double cutoff = 1.0 / ratio, pi = 3.14159265358979323846;
            constexpr int half = 16;
            for(size_t n = 0; n < outFrames; ++n)
            {
                const double center = double(n) * ratio;
                const long first = long(std::floor(center)) - half * long(std::ceil(ratio)) + 1, last = long(std::floor(center)) + half * long(std::ceil(ratio));
                const double span = double(half) * ratio;
                double acc = 0, norm = 0;
                for(long k = first; k <= last; ++k)
                {
                    const double d = double(k) - center;
                    if(std::abs(d) >= span) continue;
                    const double x = pi * d * cutoff;
                    const double sinc = d == 0 ? 1.0 : std::sin(x) / x;
                    const double w = 0.5 + 0.5 * std::cos(pi * d / span);
                    const double tap = sinc * w * cutoff;
                    const double s = (k >= 0 && size_t(k) < frames) ? double(pcm[k]) : 0.0;
                    acc += tap * s; norm += tap;
                }
                out[n] = float(norm != 0 ? acc / norm : 0.0);
            }
            return out;
        }
    }

    // ---- The sample bank --------------------------------------------------------------------------------------------
    enum class MdSampleStatus : int32_t
    {
        Ok = 0,
        SlotRange = 1,      // slot index outside 1..sampleSlots (or buffer outside 1..ramBuffers)
        Empty = 2,          // no frames
        OverBudget = 3,     // the stored size would exceed the byte budget; nothing was changed
        BadRate = 4,
        BadLoop = 5,
        BadPacked = 6
    };

    // Capability limits of a host. None of these is a hardware constant.
    struct MdSampleLimits
    {
        uint32_t sampleSlots = 128;       // user sample slots (ROM-01..48 are slots 1..48)
        uint32_t ramBuffers = 8;          // record / RAM-P buffers (RAM-R1..4 / RAM-P1..4 are 1..4)
        uint64_t byteBudget = uint64_t(64) << 20;   // sample memory shared by everything below and the host's other samples
    };

    // Owns the packed sample memory. Allocation happens on the control thread only (never in a render callback); the audio
    // thread reads views. Every stored region is [pad][words][pad][pad] so that a read slightly outside a sample is defined.
    class MdSampleBank
    {
    public:
        static constexpr uint32_t padWord = 0x7ff7ff;
        static constexpr size_t padWords = 3;
        static constexpr uint32_t ramFlag = 0x8000;    // source value of RAM buffer j is ramFlag + j

        // The packed words of a region, shared so that a host can build them on its own thread and hand them over without a copy
        // (adoptSlot / adoptRam) and retire the previous ones elsewhere. Behaves like the vector it holds.
        struct SharedWords
        {
            std::shared_ptr<std::vector<uint32_t>> p;
            [[nodiscard]] size_t size() const { return p ? p->size() : 0; }
            [[nodiscard]] bool empty() const { return size() == 0; }
            uint32_t* data() { return p ? p->data() : nullptr; }
            [[nodiscard]] const uint32_t* data() const { return p ? p->data() : nullptr; }
            std::vector<uint32_t>::iterator begin() { return p->begin(); }
            uint32_t& operator[](const size_t i) { return (*p)[i]; }
            const uint32_t& operator[](const size_t i) const { return (*p)[i]; }
            void assign(const size_t n, const uint32_t v) { p = std::make_shared<std::vector<uint32_t>>(n, v); }
        };

        // Slices of a sample (docs/SEQUENCER.md (Sample slicer)): a fixed table of [start, end) in frames of the converted sample, per slot or RAM buffer. Plain
        // data, no allocation to change it (the table is part of the bank's storage, sized when the bank is configured), so a host may
        // set it on its audio thread from a bounded numeric event. `active` = the player plays by slice (the STRT knob is the SLICE knob).
        static constexpr size_t maxSlices = 64;
        struct Slice
        {
            int64_t start = 0, end = 0;     // frames, 0 <= start < end <= length
            uint8_t reverse = 0;            // play this slice backwards
        };
        struct SliceMap
        {
            std::array<Slice, maxSlices> slices{};
            uint32_t count = 0;
            uint8_t active = 0;
        };

        struct Region
        {
            SharedWords words;
            int64_t length = 0;     // samples (codes)
            int64_t loop = -1;
            int32_t rate = 0;
            bool used = false;
            int32_t stream = -1;      // a streamed slot (docs/STREAMING.md S3): the fna::stream id of its words; `words` is empty
            int64_t streamWords = 0;
        };

        struct Usage
        {
            uint64_t budget = 0, used = 0;      // bytes of the bank (slots and buffers)
            uint32_t slotsUsed = 0, buffersUsed = 0;
        };

        [[nodiscard]] static uint64_t bytesFor(const int64_t codes)
        {
            return (uint64_t((codes + 1) / 2) + padWords) * sizeof(uint32_t);
        }

        bool configure(const MdSampleLimits& limits, const uint64_t reservedBytes = 0)
        {
            if(limits.sampleSlots == 0 || limits.sampleSlots > 65000 || limits.ramBuffers > 1000) return false;
            m_limits = limits;
            m_reserved = reservedBytes;
            m_slots.assign(limits.sampleSlots + 1, Region{});
            m_rams.assign(limits.ramBuffers + 1, Region{});
            m_sliceMaps.assign(limits.sampleSlots + 1 + limits.ramBuffers + 1, SliceMap{});
            m_used = 0;
            return true;
        }
        void setReservedBytes(const uint64_t bytes) { m_reserved = bytes; }
        [[nodiscard]] const MdSampleLimits& limits() const { return m_limits; }
        [[nodiscard]] uint64_t reservedBytes() const { return m_reserved; }

        [[nodiscard]] Usage usage() const
        {
            Usage u;
            u.budget = m_limits.byteBudget; u.used = m_used + m_reserved;
            for(size_t i = 1; i < m_slots.size(); ++i) u.slotsUsed += m_slots[i].used;
            for(size_t i = 1; i < m_rams.size(); ++i) u.buffersUsed += m_rams[i].used;
            return u;
        }
        [[nodiscard]] uint64_t freeBytes() const { return (m_used + m_reserved >= m_limits.byteBudget) ? 0 : m_limits.byteBudget - m_used - m_reserved; }
        [[nodiscard]] bool slotValid(const uint32_t slot) const { return slot >= 1 && slot < m_slots.size(); }
        [[nodiscard]] bool ramValid(const uint32_t j) const { return j >= 1 && j < m_rams.size(); }
        [[nodiscard]] const Region* slot(const uint32_t slot) const { return slotValid(slot) ? &m_slots[slot] : nullptr; }
        [[nodiscard]] const Region* ram(const uint32_t j) const { return ramValid(j) ? &m_rams[j] : nullptr; }
        // ---- slices (source value as in source(): 1..sampleSlots = slot, ramFlag + j = RAM buffer j) ----
        [[nodiscard]] const SliceMap* slices(const uint32_t value) const
        {
            const size_t at = sliceIndex(value);
            return at < m_sliceMaps.size() ? &m_sliceMaps[at] : nullptr;
        }
        // Replaces the table of a source that holds audio. Refused (nothing changes): no audio there, too many slices, a slice outside the
        // sample, empty, or two slices overlapping unsorted is NOT refused (slices may overlap: the order is the user's).
        MdSampleStatus setSlices(const uint32_t value, const Slice* list, const uint32_t count, const bool active)
        {
            const size_t at = sliceIndex(value);
            const Region* r = value >= ramFlag ? ram(value - ramFlag) : slot(value);
            if(at >= m_sliceMaps.size() || !r) return MdSampleStatus::SlotRange;
            if(!r->used) return MdSampleStatus::Empty;
            if(count > maxSlices || (count > 0 && !list)) return MdSampleStatus::BadPacked;
            for(uint32_t i = 0; i < count; ++i)
                if(list[i].start < 0 || list[i].end <= list[i].start || list[i].end > r->length) return MdSampleStatus::BadLoop;
            auto& m = m_sliceMaps[at];
            for(uint32_t i = 0; i < count; ++i) { m.slices[i] = list[i]; m.slices[i].reverse = list[i].reverse ? 1 : 0; }
            m.count = count;
            m.active = (active && count > 0) ? 1 : 0;
            return MdSampleStatus::Ok;
        }
        void clearSlices(const uint32_t value) { const size_t at = sliceIndex(value); if(at < m_sliceMaps.size()) m_sliceMaps[at] = SliceMap{}; }
        [[nodiscard]] uint64_t slotBytes(const uint32_t s) const { return slotValid(s) ? m_slots[s].words.size() * sizeof(uint32_t) : 0; }
        [[nodiscard]] uint64_t ramBytes(const uint32_t j) const { return ramValid(j) ? m_rams[j].words.size() * sizeof(uint32_t) : 0; }

        // User audio (any rate) into a slot, converted with the law table. loop < 0 = no loop (frames of the converted sample).
        MdSampleStatus loadPcm(const MdSampleTables& tables, const uint32_t slotIndex, const float* pcm, const size_t frames,
                               const double sampleRate, const int64_t loopFrame = -1)
        {
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            if(!pcm || frames == 0) return MdSampleStatus::Empty;
            if(!(sampleRate >= mdSampleImport::minimumRate && sampleRate <= 768000.0)) return MdSampleStatus::BadRate;
            if(loopFrame >= int64_t(frames)) return MdSampleStatus::BadLoop;
            // size check before any conversion work
            const double factor = sampleRate > mdSampleImport::nativeRate ? mdSampleImport::nativeRate / sampleRate : 1.0;
            const int64_t estimated = int64_t(std::floor(double(frames) * factor + 1e-6));
            if(estimated < 1) return MdSampleStatus::Empty;
            if(!fits(slotIndex, false, estimated)) return MdSampleStatus::OverBudget;
            std::vector<float> resampled;
            const float* source = pcm; size_t count = frames;
            if(sampleRate > mdSampleImport::nativeRate) { resampled = mdSampleImport::resampleDown(pcm, frames, sampleRate); source = resampled.data(); count = resampled.size(); }
            if(count == 0) return MdSampleStatus::Empty;
            std::vector<int16_t> pcm16(count);
            for(size_t i = 0; i < count; ++i) pcm16[i] = mdSampleImport::toPcm16(source[i]);
            Region next;
            next.words.assign(size_t(bytesFor(int64_t(count)) / sizeof(uint32_t)), padWord);
            mdSampleImport::packPcm16(tables.law, pcm16.data(), count, next.words.data() + 1);
            next.length = int64_t(count);
            next.loop = loopFrame < 0 ? -1 : int64_t(std::floor(double(loopFrame) * factor));
            if(next.loop >= next.length) next.loop = next.length - 1;
            next.rate = mdSampleImport::rateScale(sampleRate);
            next.used = true;
            return place(m_slots[slotIndex], std::move(next));
        }

        // User audio (any rate) straight into RAM buffer j (RAM-P j plays it; RAM-R j records over it): converted outside the audio callback with
        // the law table, the buffer sized to the audio. Replaces the buffer; slices of the old content are dropped. Nothing changes on a refusal.
        MdSampleStatus loadRamPcm(const MdSampleTables& tables, const uint32_t j, const float* pcm, const size_t frames, const double sampleRate)
        {
            if(!ramValid(j)) return MdSampleStatus::SlotRange;
            // budget check before any allocation: exceptions are compiled out in the WASM worklet, so a bad_alloc would abort it
            if(pcm && frames > 0 && sampleRate >= mdSampleImport::minimumRate && sampleRate <= 768000.0)
            {
                const double factor = sampleRate > mdSampleImport::nativeRate ? mdSampleImport::nativeRate / sampleRate : 1.0;
                if(!fits(j, true, int64_t(std::ceil(double(frames) * factor)) + 1)) return MdSampleStatus::OverBudget;
            }
            Built built;
            const auto status = build(tables, pcm, frames, sampleRate, -1, built);
            if(status != MdSampleStatus::Ok) return status;
            MdSampleStatus placed{};
            (void)adoptRam(j, std::move(built.words), placed, built.length, built.rate);
            return placed;
        }

        // Streaming import for long samples at 44.1 kHz or below: begin, any number of chunks, end. The converted words are built in
        // place, so the transient memory is the chunk, not the whole float PCM. A source rate above 44.1 kHz needs loadPcm.
        MdSampleStatus beginLoad(const uint32_t slotIndex, const int64_t frames, const double sampleRate, const int64_t loopFrame = -1)
        {
            m_pending = Pending{};
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            if(frames <= 0) return MdSampleStatus::Empty;
            if(!(sampleRate >= mdSampleImport::minimumRate && sampleRate <= mdSampleImport::nativeRate)) return MdSampleStatus::BadRate;
            if(loopFrame >= frames) return MdSampleStatus::BadLoop;
            if(!fits(slotIndex, false, frames)) return MdSampleStatus::OverBudget;
            m_pending.active = true; m_pending.slot = slotIndex; m_pending.frames = frames;
            m_pending.next.words.assign(size_t(bytesFor(frames) / sizeof(uint32_t)), padWord);
            m_pending.next.length = frames; m_pending.next.loop = loopFrame < 0 ? -1 : loopFrame;
            m_pending.next.rate = mdSampleImport::rateScale(sampleRate); m_pending.next.used = true;
            return MdSampleStatus::Ok;
        }
        MdSampleStatus appendLoad(const MdSampleTables& tables, const float* pcm, const size_t count)
        {
            if(!m_pending.active) return MdSampleStatus::Empty;
            if(!pcm || int64_t(count) > m_pending.frames - m_pending.filled) { m_pending = Pending{}; return MdSampleStatus::BadPacked; }
            auto& words = m_pending.next.words;
            for(size_t i = 0; i < count; ++i)
            {
                const uint32_t code = tables.law[uint16_t(mdSampleImport::toPcm16(pcm[i]))];
                const int64_t at = m_pending.filled++;
                uint32_t& w = words[size_t(1 + at / 2)];
                w = (at & 1) ? ((w & 0xfff000u) | code) : ((code << 12) | 0x7ffu);
            }
            return MdSampleStatus::Ok;
        }
        MdSampleStatus endLoad()
        {
            if(!m_pending.active) return MdSampleStatus::Empty;
            const bool complete = m_pending.filled == m_pending.frames;
            const uint32_t slotIndex = m_pending.slot;
            Region next = std::move(m_pending.next);
            m_pending = Pending{};
            if(!complete) return MdSampleStatus::BadPacked;
            return place(m_slots[slotIndex], std::move(next));
        }
        void cancelLoad() { m_pending = Pending{}; }

        // Streaming import of already packed words (a browser page converted the audio off the audio thread, docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record) "Preparing
        // samples"): begin allocates the region once, each append copies a slice of words into place (no conversion, bounded work per call), end
        // places it. `length` is in codes, `wordCount` the words the page will send in total ((length + 1) / 2). Bit for bit what loadPacked stores.
        MdSampleStatus beginPacked(const uint32_t slotIndex, const int64_t length, const int32_t rate, const int64_t loop)
        {
            m_pending = Pending{};
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            if(length <= 0) return MdSampleStatus::Empty;
            if(rate <= 0 || rate > mdSampleImport::nativeRateScale) return MdSampleStatus::BadRate;
            if(loop >= length) return MdSampleStatus::BadLoop;
            if(!fits(slotIndex, false, length)) return MdSampleStatus::OverBudget;
            m_pending.active = true; m_pending.slot = slotIndex; m_pending.frames = (length + 1) / 2;   // counted in words for a packed load
            m_pending.next.words.assign(size_t(bytesFor(length) / sizeof(uint32_t)), padWord);
            m_pending.next.length = length; m_pending.next.loop = loop < 0 ? -1 : loop; m_pending.next.rate = rate; m_pending.next.used = true;
            return MdSampleStatus::Ok;
        }
        MdSampleStatus appendPacked(const uint32_t* words, const size_t count)
        {
            if(!m_pending.active) return MdSampleStatus::Empty;
            if(!words || int64_t(count) > m_pending.frames - m_pending.filled) { m_pending = Pending{}; return MdSampleStatus::BadPacked; }
            std::copy(words, words + count, m_pending.next.words.begin() + 1 + m_pending.filled);
            m_pending.filled += int64_t(count);
            return MdSampleStatus::Ok;
        }
        MdSampleStatus endPacked() { return endLoad(); }

        // Already packed words (a bundle, a SysEx conversion, a restored project): stored as given, bit for bit.
        MdSampleStatus loadPacked(const uint32_t slotIndex, const uint32_t* words, const size_t wordCount, const int64_t length,
                                  const int32_t rate, const int64_t loop = -1)
        {
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            if(!words || length <= 0) return MdSampleStatus::Empty;
            if(rate <= 0 || rate > mdSampleImport::nativeRateScale) return MdSampleStatus::BadRate;
            if(wordCount != size_t((length + 1) / 2) || loop >= length) return MdSampleStatus::BadPacked;
            if(!fits(slotIndex, false, length)) return MdSampleStatus::OverBudget;
            Region next;
            next.words.assign(size_t(bytesFor(length) / sizeof(uint32_t)), padWord);
            std::copy(words, words + wordCount, next.words.begin() + 1);
            next.length = length; next.loop = loop < 0 ? -1 : loop; next.rate = rate; next.used = true;
            return place(m_slots[slotIndex], std::move(next));
        }

        // A slot whose words live in the streaming core (S3/S4): no memory here, only what the player needs. The stream holds `words` packed words (fnaMdStream.h units).
        MdSampleStatus setStream(const uint32_t slotIndex, const int32_t stream, const int64_t words, const int64_t length, const int64_t loop, const int32_t rate)
        {
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            if(stream < 0 || words <= 0 || length <= 0 || length > words * 2 || rate <= 0 || rate > mdSampleImport::nativeRateScale) return MdSampleStatus::BadPacked;
            release(m_slots[slotIndex]);
            Region r; r.length = length; r.loop = loop < 0 ? -1 : loop; r.rate = rate; r.used = true; r.stream = stream; r.streamWords = words;
            m_slots[slotIndex] = std::move(r);
            return MdSampleStatus::Ok;
        }

        MdSampleStatus clearSlot(const uint32_t slotIndex)
        {
            if(!slotValid(slotIndex)) return MdSampleStatus::SlotRange;
            release(m_slots[slotIndex]);
            return MdSampleStatus::Ok;
        }

        // A RAM buffer (RAM-P / RAM-R j): `capacityCodes` codes of recording space. Replaces any recording.
        MdSampleStatus allocateRam(const uint32_t j, const int64_t capacityCodes)
        {
            if(!ramValid(j)) return MdSampleStatus::SlotRange;
            if(capacityCodes <= 0) return MdSampleStatus::Empty;
            if(!fits(j, true, capacityCodes)) return MdSampleStatus::OverBudget;
            Region next;
            next.words.assign(size_t(bytesFor(capacityCodes) / sizeof(uint32_t)), 0u);
            next.words[0] = next.words[next.words.size() - 1] = next.words[next.words.size() - 2] = next.words[next.words.size() - 3] = padWord;
            next.length = 0; next.loop = -1; next.rate = mdSampleImport::nativeRateScale; next.used = true;
            return place(m_rams[j], std::move(next));
        }
        // Restores a recording (packed words as the recorder produced them).
        MdSampleStatus loadRam(const uint32_t j, const int64_t capacityCodes, const uint32_t* words, const int64_t length, const int32_t rate)
        {
            if(!ramValid(j)) return MdSampleStatus::SlotRange;
            if(length < 0 || length > capacityCodes || (length > 0 && !words)) return MdSampleStatus::BadPacked;
            if(rate <= 0 || rate > mdSampleImport::nativeRateScale) return MdSampleStatus::BadRate;
            const auto status = allocateRam(j, capacityCodes);
            if(status != MdSampleStatus::Ok) return status;
            auto& r = m_rams[j];
            if(length > 0) std::copy(words, words + (length + 1) / 2, r.words.begin() + 1);
            r.length = length; r.rate = rate;
            return MdSampleStatus::Ok;
        }
        MdSampleStatus clearRam(const uint32_t j)
        {
            if(!ramValid(j)) return MdSampleStatus::SlotRange;
            release(m_rams[j]);
            return MdSampleStatus::Ok;
        }
        [[nodiscard]] int64_t ramCapacityCodes(const uint32_t j) const
        {
            const auto* r = ram(j);
            return (r && r->used) ? int64_t(r->words.size() - padWords) * 2 : 0;
        }

        // Views for the engine. A source value: 0 = none, 1..sampleSlots = slot, ramFlag + j = RAM buffer j.
        [[nodiscard]] bool source(const uint32_t value, MdSampleSource& out) const
        {
            const Region* r = nullptr;
            if(value >= ramFlag) r = ram(value - ramFlag); else r = slot(value);
            if(r && r->used && r->stream >= 0)
            {
                out.bank = nullptr; out.bankWords = 0; out.startWord = 1; out.streamId = r->stream; out.streamWords = r->streamWords;
                out.length = r->length; out.loop = r->loop; out.rate = r->rate;
                return true;
            }
            if(!r || !r->used || r->words.empty()) return false;
            out.bank = r->words.data(); out.bankWords = r->words.size(); out.startWord = 1;
            out.length = r->length; out.loop = r->loop; out.rate = r->rate;
            return true;
        }
        [[nodiscard]] MdSampleRecordTarget* recordTarget(const uint32_t j, MdSampleRecordTarget& out)
        {
            if(!ramValid(j) || !m_rams[j].used) return nullptr;
            auto& r = m_rams[j];
            out.bank = r.words.data(); out.bankWords = r.words.size(); out.startWord = 1;
            out.capacity = int64_t(r.words.size() - padWords) * 2; out.length = r.length; out.rate = r.rate;
            return &out;
        }
        void commitRecording(const uint32_t j, const MdSampleRecordTarget& target)
        {
            if(ramValid(j) && m_rams[j].used) { m_rams[j].length = target.length; m_rams[j].rate = target.rate ? target.rate : m_rams[j].rate; }
        }

        // ---- host-built content (a plug-in host converts on its message thread and hands the result to the audio thread) ----
        // The words of an imported sample, [pad][words][pad x3], plus what the slot needs to play them. No bank state is read or changed.
        struct Built { std::shared_ptr<std::vector<uint32_t>> words; int64_t length = 0, loop = -1; int32_t rate = 0; };
        static MdSampleStatus build(const MdSampleTables& tables, const float* pcm, const size_t frames, const double sampleRate, const int64_t loopFrame, Built& out)
        {
            out = Built{};
            if(!pcm || frames == 0) return MdSampleStatus::Empty;
            if(!(sampleRate >= mdSampleImport::minimumRate && sampleRate <= 768000.0)) return MdSampleStatus::BadRate;
            if(loopFrame >= int64_t(frames)) return MdSampleStatus::BadLoop;
            const double factor = sampleRate > mdSampleImport::nativeRate ? mdSampleImport::nativeRate / sampleRate : 1.0;
            std::vector<float> resampled;
            const float* source = pcm; size_t count = frames;
            if(sampleRate > mdSampleImport::nativeRate) { resampled = mdSampleImport::resampleDown(pcm, frames, sampleRate); source = resampled.data(); count = resampled.size(); }
            if(count == 0) return MdSampleStatus::Empty;
            std::vector<int16_t> pcm16(count);
            for(size_t i = 0; i < count; ++i) pcm16[i] = mdSampleImport::toPcm16(source[i]);
            out.words = std::make_shared<std::vector<uint32_t>>(size_t(bytesFor(int64_t(count)) / sizeof(uint32_t)), padWord);
            mdSampleImport::packPcm16(tables.law, pcm16.data(), count, out.words->data() + 1);
            out.length = int64_t(count);
            out.loop = loopFrame < 0 ? -1 : int64_t(std::floor(double(loopFrame) * factor));
            if(out.loop >= out.length) out.loop = out.length - 1;
            out.rate = mdSampleImport::rateScale(sampleRate);
            return MdSampleStatus::Ok;
        }
        // An empty RAM buffer of `capacityCodes` codes.
        static std::shared_ptr<std::vector<uint32_t>> buildRam(const int64_t capacityCodes)
        {
            auto words = std::make_shared<std::vector<uint32_t>>(size_t(bytesFor(capacityCodes) / sizeof(uint32_t)), 0u);
            for(size_t i = 0; i < padWords; ++i) (*words)[words->size() - 1 - i] = padWord;
            (*words)[0] = padWord;
            return words;
        }
        // Installs built content into a slot or buffer. Allocates nothing; the previous words are returned so that the caller can
        // free them away from the audio thread. On refusal (status != Ok) nothing changes and `words` comes back.
        std::shared_ptr<std::vector<uint32_t>> adoptSlot(const uint32_t slotIndex, Built built, MdSampleStatus& status)
        {
            if(!slotValid(slotIndex)) { status = MdSampleStatus::SlotRange; return built.words; }
            if(!built.words || built.length <= 0) { status = MdSampleStatus::Empty; return built.words; }
            const uint64_t oldBytes = m_slots[slotIndex].words.size() * sizeof(uint32_t), newBytes = built.words->size() * sizeof(uint32_t);
            const uint64_t others = m_used - oldBytes + m_reserved;
            if(!(others <= m_limits.byteBudget && newBytes <= m_limits.byteBudget - others)) { status = MdSampleStatus::OverBudget; return built.words; }
            auto previous = m_slots[slotIndex].words.p;
            m_used = m_used - oldBytes + newBytes;
            auto& r = m_slots[slotIndex];
            r.words.p = std::move(built.words); r.length = built.length; r.loop = built.loop; r.rate = built.rate; r.used = true;
            dropSlicesOf(r);
            status = MdSampleStatus::Ok;
            return previous;
        }
        // `length` and `rate` publish a restored recording (the plug-in state): the codes already in the words and their rate word.
        std::shared_ptr<std::vector<uint32_t>> adoptRam(const uint32_t j, std::shared_ptr<std::vector<uint32_t>> words, MdSampleStatus& status,
                                                        const int64_t length = 0, const int32_t rate = mdSampleImport::nativeRateScale)
        {
            if(!ramValid(j)) { status = MdSampleStatus::SlotRange; return words; }
            if(!words || words->size() <= padWords + 1) { status = MdSampleStatus::Empty; return words; }
            if(length < 0 || length > int64_t(words->size() - padWords) * 2 || rate <= 0 || rate > mdSampleImport::nativeRateScale) { status = MdSampleStatus::BadPacked; return words; }
            const uint64_t oldBytes = m_rams[j].words.size() * sizeof(uint32_t), newBytes = words->size() * sizeof(uint32_t);
            const uint64_t others = m_used - oldBytes + m_reserved;
            if(!(others <= m_limits.byteBudget && newBytes <= m_limits.byteBudget - others)) { status = MdSampleStatus::OverBudget; return words; }
            auto previous = m_rams[j].words.p;
            m_used = m_used - oldBytes + newBytes;
            auto& r = m_rams[j];
            r.words.p = std::move(words); r.length = length; r.loop = -1; r.rate = rate; r.used = true;
            dropSlicesOf(r);
            status = MdSampleStatus::Ok;
            return previous;
        }
        // Slot or buffer content for a host that keeps its own copy (state saving): the shared words of a slot.
        [[nodiscard]] std::shared_ptr<const std::vector<uint32_t>> slotWords(const uint32_t s) const { return slotValid(s) ? m_slots[s].words.p : nullptr; }

    private:
        [[nodiscard]] size_t sliceIndex(const uint32_t value) const
        {
            if(value >= ramFlag) { const uint32_t j = value - ramFlag; return ramValid(j) ? m_slots.size() + j : size_t(-1); }
            return slotValid(value) ? size_t(value) : size_t(-1);
        }
        // Would a region of `codes` codes in this index fit, counting what it replaces?
        bool fits(const uint32_t index, const bool ram, const int64_t codes) const
        {
            const auto& old = ram ? m_rams[index] : m_slots[index];
            const uint64_t oldBytes = old.words.size() * sizeof(uint32_t);
            const uint64_t newBytes = bytesFor(codes);
            const uint64_t others = m_used - oldBytes + m_reserved;
            return others <= m_limits.byteBudget && newBytes <= m_limits.byteBudget - others;
        }
        MdSampleStatus place(Region& target, Region&& next)
        {
            m_used = m_used - target.words.size() * sizeof(uint32_t) + next.words.size() * sizeof(uint32_t);
            target = std::move(next);
            dropSlicesOf(target);
            return MdSampleStatus::Ok;
        }
        void release(Region& r)
        {
            m_used -= r.words.size() * sizeof(uint32_t);
            r = Region{};
            dropSlicesOf(r);
        }
        // New or removed audio invalidates the slices of that source.
        void dropSlicesOf(const Region& r)
        {
            const Region* first = m_slots.data();
            if(&r >= first && &r < first + m_slots.size()) { m_sliceMaps[size_t(&r - first)] = SliceMap{}; return; }
            const Region* ramFirst = m_rams.data();
            if(&r >= ramFirst && &r < ramFirst + m_rams.size()) m_sliceMaps[m_slots.size() + size_t(&r - ramFirst)] = SliceMap{};
        }

        struct Pending { bool active = false; uint32_t slot = 0; int64_t frames = 0, filled = 0; Region next; };
        Pending m_pending;
        MdSampleLimits m_limits{};
        uint64_t m_used = 0, m_reserved = 0;
        std::vector<Region> m_slots, m_rams;
        std::vector<SliceMap> m_sliceMaps;   // slots 0..sampleSlots, then RAM buffers 0..ramBuffers
    };
}
