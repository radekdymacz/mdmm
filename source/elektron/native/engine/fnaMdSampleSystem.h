#pragma once

#include "fnaMdSampleBank.h"
#include "fnaMdSampleFnaTables.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    // Per-track settings of the two sample machines (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)). Plain data: it is copied with the track.
    struct MdSampleParameters
    {
        // Player knobs 0..127: PTCH DEC HOLD BRR STRT END RTRG RTIM (the CPU writer takes 128 * knob).
        std::array<uint8_t, 8> knobs{64, 127, 0, 0, 0, 127, 0, 0};
        // Recorder knobs 0..127: MLEV MBAL ILEV IBAL CUE1 CUE2 LEN RATE.
        std::array<uint8_t, 8> recorderKnobs{110, 64, 0, 64, 100, 0, 127, 127};
        // What the player plays: 0 = nothing, 1..sampleSlots = a user sample slot (ROM-01..48 are slots 1..48),
        // MdSampleBank::ramFlag + j = RAM buffer j (RAM-P1..4 are 1..4).
        uint32_t source = 0;
        // The RAM buffer the recorder records into (RAM-R1..4 are 1..4).
        uint32_t recordBuffer = 1;
        // FNA extension (not in the original): sample-frame START / END and record length; -1 = the original knob law.
        int64_t startFrame = -1, endFrame = -1, recordFrames = -1;
        // Capacity to allocate when the recorder's buffer is empty (codes); 0 = the host default.
        int64_t recordCapacity = 0;
        // Live LFO (docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode))): the machine writer's effective 14-bit words replace 128 * knob for the parameters whose bit
        // is set (bit i = positional parameter i). Runtime state of the engine, never stored in a project.
        std::array<uint16_t, 8> words{}, recorderWords{};
        uint8_t wordMask = 0, recorderWordMask = 0;
        [[nodiscard]] uint32_t playerWord(const size_t i) const { return ((wordMask >> i) & 1u) ? words[i] : uint32_t(knobs[i]) * 128u; }
        [[nodiscard]] uint32_t recorderWord(const size_t i) const { return ((recorderWordMask >> i) & 1u) ? recorderWords[i] : uint32_t(recorderKnobs[i]) * 128u; }
    };

    // The sample machines' runtime: the bank, the table source, the recorders' state. Owned by the Engine; allocation (bank changes)
    // happens on the control side, never inside a render callback.
    class MdSampleSystem
    {
    public:
        static constexpr size_t trackCount = 128;   // storage for the engine's maximum track count; the recorders are allocated on demand (Engine static_assert)
        static constexpr int64_t defaultRecordCodes = 441000;   // ten seconds at the native scale

        MdSampleSystem() { configure(MdSampleLimits{}); }

        bool configure(const MdSampleLimits& limits)
        {
            if(!m_bank->configure(limits, m_reserved)) return false;
            m_owner.fill(0);
            m_recorders.clear();
            return true;
        }
        // Back to an empty bank with the same limits (resetProject).
        // false: a recording needs a buffer the host already gave the bank (plug-in hosts; the default allocates for the browser and tests).
        void setAllocateOnTrigger(const bool on) { m_allocateOnTrigger = on; }
        // The browser host: the buffer of a recorder machine is allocated when the track selects the machine or names its buffer (a control message, between
        // render quanta), never at the trigger inside rendering. Turns allocate-on-trigger off. Hosts that give the bank their own buffers leave this off.
        void setProvisionOnSelect(const bool on) { m_provisionOnSelect = on; if(on) m_allocateOnTrigger = false; }
        [[nodiscard]] bool provisionOnSelect() const { return m_provisionOnSelect; }
        // Control-side buffer for a recorder: `capacityCodes` (<= 0: the default ten seconds), shrunk to what the budget has free, as the trigger would.
        // True when the buffer has the wanted capacity afterwards (or the nearest the budget allows) and is usable.
        bool provisionRecordBuffer(const uint32_t j, const int64_t capacityCodes)
        {
            if(!m_provisionOnSelect || !m_bank->ramValid(j)) return false;
            if(m_bank->ram(j)->used && (capacityCodes <= 0 || m_bank->ramCapacityCodes(j) == capacityCodes)) return true;
            const int64_t want = capacityCodes > 0 ? capacityCodes : defaultRecordCodes;
            int64_t capacity = want;
            const uint64_t freeBytes = m_bank->freeBytes() + m_bank->ramBytes(j);
            const int64_t fitting = freeBytes > MdSampleBank::padWords * 4 + 16 ? int64_t((freeBytes / 4 - MdSampleBank::padWords) * 2) : 0;
            if(capacity > fitting) capacity = fitting;
            return capacity >= 64 && m_bank->allocateRam(j, capacity) == MdSampleStatus::Ok;
        }
        void reset() { m_reserved = 0; configure(m_bank->limits()); }
        // A project reset (Engine::resetProject). A host that loads the bank outside the project's commands (the browser: the page's sample manager and the Breaks
        // pack, fnaWebApi.cpp) keeps its slots, RAM buffers and slice tables, because nothing in the new project's commands would bring them back (a Roll and a Set
        // load start with reset-project since 2026-10-31); only the per-track recorder state goes. Every other host empties the bank and re-adopts its assets (Applier::replay).
        // keeps the recorder vector and its prepared staging: a Roll must not allocate or free on the render thread (review D4)
        void resetProject() { if(m_hostOwnsBank) { m_owner.fill(0); for(auto& r : m_recorders) r.active = false; } else reset(); }
        void setHostOwnsBank(const bool on) { m_hostOwnsBank = on; }
        [[nodiscard]] bool hostOwnsBank() const { return m_hostOwnsBank; }
        void setTableSource(const TableSource requested) { const TableSource source = effectiveTableSource(requested); if(source == TableSource::Fna) (void)fnaTables(); m_source = source; }   // generated here, not in a render callback
        // Control-side preparation of the recorder state (allocates); called when a track selects the recorder machine.
        void reserveRecorders() { if(m_recorders.size() != trackCount) m_recorders.resize(trackCount); }
        [[nodiscard]] TableSource tableSource() const { return m_source; }
        // The FNA data is generated once per process, on first use (about 170 KB, identical for every engine).
        [[nodiscard]] static const MdSampleFnaTables& fnaTables()
        {
            static const std::unique_ptr<const MdSampleFnaTables> tables = [] { auto t = std::make_unique<MdSampleFnaTables>(); t->generate(); return std::unique_ptr<const MdSampleFnaTables>(std::move(t)); }();
            return *tables;
        }
        [[nodiscard]] MdSampleTables tables() const { return m_source == TableSource::Original ? MdSampleFnaTables::original() : fnaTables().fna(); }
        MdSampleBank& bank() { return *m_bank; }
        [[nodiscard]] const MdSampleBank& bank() const { return *m_bank; }
        void setReservedBytes(const uint64_t bytes) { m_reserved = bytes; m_bank->setReservedBytes(bytes); }

        // Which variant of the CPU writer a source uses: ROM-01..24 the first, everything else the second.
        [[nodiscard]] static MdSamplePlayer::Variant variantOf(const uint32_t source)
        {
            return (source >= 1 && source <= 24) ? MdSamplePlayer::Variant::Rom1To24 : MdSamplePlayer::Variant::Rom25To48AndRam;
        }

        // The control words of a track for a pitch ratio (a pooled voice's semitone offset scales the pitch word).
        // `source` (0 = the track's own) and `sliceShift` are what a Sample / Slice modulator chose for this voice at its trig (fnaMdControlPass.h sampleParam, sliceParam).
        [[nodiscard]] bool playerRaw(const MdSampleParameters& p, const double pitchRatio, MdSamplePlayer::Raw& raw, const uint32_t source = 0, const int32_t sliceShift = 0) const
        {
            const uint32_t played = source != 0 ? source : p.source;
            MdSamplePlayer::EffectiveWords words{};
            for(size_t i = 0; i < 8; ++i) words[i] = p.playerWord(i);
            if(!MdSamplePlayer::setControls(variantOf(played), words, tables(), raw)) return false;
            if(pitchRatio != 1.0) raw.pitch = int32_t(std::clamp(std::floor(double(raw.pitch) * pitchRatio + 0.5), 0.0, 8388607.0));
            raw.startFrame = p.startFrame; raw.endFrame = p.endFrame;
            // Slice mode (docs/SEQUENCER.md (Sample slicer)): the source holds an active slice table, so STRT is the SLICE knob (lockable and LFO-able like
            // any knob: it is the same 14-bit word) and the slice sets START and END in frames (END before START = reverse).
            if(const auto* map = m_bank->slices(played); map && map->active && map->count > 0)
            {
                const auto& slice = map->slices[shiftIndex(sliceIndex(*map, p.playerWord(4)), sliceShift, map->count)];
                if(slice.reverse) { raw.startFrame = slice.end - 1; raw.endFrame = slice.start; }
                else { raw.startFrame = slice.start; raw.endFrame = slice.end; }
            }
            return true;
        }
        // Slice pads: note 36 plays slice 0 (the General MIDI / MPC pad layout), 37 slice 1, up to 64 slices.
        static constexpr uint32_t slicePadBase = 36;
        // The knob value (0..127) that selects slice i of n: the smallest one, so chop-to-pattern and pads agree with sliceIndex.
        [[nodiscard]] static uint32_t sliceKnobFor(const size_t i, const size_t n) { return uint32_t((i * 128 + n - 1) / n); }
        // The slice a SLICE knob word (0..16383, 128 * knob) selects: proportional, so that every slice is reachable for up to 128 slices
        // and a modulation sweep covers the whole table. Always inside the table.
        [[nodiscard]] static size_t sliceIndex(const MdSampleBank::SliceMap& map, const uint32_t word)
        {
            const uint64_t i = (uint64_t(std::min<uint32_t>(word, 16383)) * map.count) >> 14;
            return size_t(std::min<uint64_t>(i, map.count - 1));
        }

        // A track's player source (the bank view); false when nothing is loaded. `source` 0 = the track's own (see playerRaw).
        [[nodiscard]] bool playerSource(const MdSampleParameters& p, MdSampleSource& out, const uint32_t source = 0) const
        { const uint32_t played = source != 0 ? source : p.source; return played != 0 && m_bank->source(played, out); }

        // ---- Sample and Slice modulation (docs/MIXER.md (Modulators) section 0, "Sample and Slice", Radek 2026-10-31) ----
        // A modulator's value is sampled at each trig; the sample player turns it into a whole number of steps and shifts the track's own sample (or slice) by it,
        // wrapping round the loaded ones. Full depth (an overlay-law delta of +-16256) is +-travelFull steps; the rounding is half away from zero.
        static constexpr int32_t travelFull = 32, travelUnit = 16256;
        [[nodiscard]] static int32_t travelSteps(const int32_t delta)
        {
            const int64_t n = int64_t(delta) * travelFull, h = travelUnit / 2;
            return int32_t(n >= 0 ? (n + h) / travelUnit : -((-n + h) / travelUnit));
        }
        // base shifted by `steps` places along the ring of the loaded sources of its kind (user slots in order, or RAM buffers when base is one): the base itself when it is
        // not loaded or is the only one. No allocation: two scans of the slot table, which has at most sampleSlots entries.
        [[nodiscard]] uint32_t shiftSource(const uint32_t base, const int32_t steps) const
        {
            if(steps == 0 || base == 0) return base;
            const bool ram = base >= MdSampleBank::ramFlag;
            const uint32_t first = ram ? MdSampleBank::ramFlag : 1u, count = ram ? m_bank->limits().ramBuffers + 1 : m_bank->limits().sampleSlots;
            MdSampleSource probe;
            int64_t n = 0, at = -1;
            for(uint32_t i = 0; i < count; ++i)
                if(m_bank->source(first + i, probe)) { if(first + i == base) at = n; ++n; }
            if(at < 0 || n < 2) return base;
            int64_t want = (at + int64_t(steps)) % n; if(want < 0) want += n;
            int64_t k = 0;
            for(uint32_t i = 0; i < count; ++i)
                if(m_bank->source(first + i, probe)) { if(k == want) return first + i; ++k; }
            return base;
        }
        // Slice index `index` shifted by `steps`, wrapping inside the table of `count` slices.
        [[nodiscard]] static size_t shiftIndex(const size_t index, const int32_t steps, const size_t count)
        {
            if(steps == 0 || count < 2) return index;
            int64_t v = (int64_t(index) + steps) % int64_t(count); if(v < 0) v += int64_t(count);
            return size_t(v);
        }

        // ---- recorders (one per track) ----
        struct Recorder
        {
            MdSampleRecorder rec;
            MdSampleRecordTarget target;
            bool prepared = false;
            bool active = false;       // triggered and holding a buffer
            uint32_t buffer = 0;
        };

        // Trigger of a recorder machine on a track: claims the buffer and starts a recording. Returns false when the buffer
        // cannot be had (the monitor still runs).
        bool triggerRecorder(const size_t track, const MdSampleParameters& p, const bool machineChanged)
        {
            if(m_recorders.size() != trackCount) m_recorders.resize(trackCount);
            auto& r = m_recorders[track];
            const uint32_t j = p.recordBuffer;
            r.active = false;
            if(!m_bank->ramValid(j)) return false;
            if(!m_bank->ram(j)->used || (p.recordCapacity > 0 && m_bank->ramCapacityCodes(j) != p.recordCapacity))
            {
                if(!m_allocateOnTrigger) return false;   // a host that must not allocate in its audio callback provides the buffer beforehand (adoptRam)
                const int64_t want = p.recordCapacity > 0 ? p.recordCapacity : defaultRecordCodes;
                int64_t capacity = want;
                // a buffer the budget cannot hold is shrunk to what is free (never silently: the host reads the capacity back)
                const uint64_t freeBytes = m_bank->freeBytes() + m_bank->ramBytes(j);
                const int64_t fitting = freeBytes > MdSampleBank::padWords * 4 + 16 ? int64_t((freeBytes / 4 - MdSampleBank::padWords) * 2) : 0;
                if(capacity > fitting) capacity = fitting;
                if(capacity < 64 || m_bank->allocateRam(j, capacity) != MdSampleStatus::Ok) return false;
            }
            if(!r.prepared) { r.rec.prepare(); r.prepared = true; }
            r.buffer = j;
            if(!m_bank->recordTarget(j, r.target)) return false;
            std::array<double, 8> knobs{};
            MdSampleRecorder::EffectiveWords w{};
            for(size_t i = 0; i < 8; ++i) w[i] = p.recorderWord(i);
            MdSampleRecorder::Raw raw;
            MdSampleRecorder::setControls(w, raw);
            raw.limitFrames = p.recordFrames;
            r.rec.setRaw(raw);
            if(machineChanged) r.rec.init();
            const size_t k = j < m_takes.size() ? j : 0;
            m_takeBefore[k] = m_bank->ram(j)->length;
            ++m_takes[k];
            r.rec.setRingStart(0x100);
            r.rec.trigger(r.target, 0, 0x100);
            m_bank->commitRecording(j, r.target);
            m_owner[j < m_owner.size() ? j : 0] = int(track) + 1;
            r.active = true;
            return true;
        }

        // One block of a recorder machine: records (when owner) and returns the monitor block.
        bool recorderBlock(const size_t track, const MdSampleParameters& p, const MdSampleRecorder::Window& external, const MdSampleRecorder::Window& mix,
                           MdSampleRecorder::WordBlock& out)
        {
            if(m_recorders.size() != trackCount) { out.fill(0); return false; }
            auto& r = m_recorders[track];
            if(!r.active || !m_bank->ramValid(r.buffer) || !m_bank->ram(r.buffer)->used) { out.fill(0); return false; }
            (void)m_bank->recordTarget(r.buffer, r.target);   // the pointer may have changed if the host reallocated outside the callback
            // live knob edits
            MdSampleRecorder::EffectiveWords w{};
            for(size_t i = 0; i < 8; ++i) w[i] = p.recorderWord(i);
            MdSampleRecorder::Raw raw = r.rec.raw();
            MdSampleRecorder::Raw next;
            MdSampleRecorder::setControls(w, next);
            next.limitFrames = raw.limitFrames;
            r.rec.setRaw(next);
            const bool owner = m_owner[r.buffer < m_owner.size() ? r.buffer : 0] == int(track) + 1;
            const bool ok = r.rec.render(tables(), r.target, owner, external, mix, out);
            if(!ok) out.fill(0);
            m_bank->commitRecording(r.buffer, r.target);
            return ok;
        }
        // How often a recording was started in buffer j: two takes of one length are told apart by it.
        [[nodiscard]] uint32_t takes(const uint32_t j) const { return m_takes[j < m_takes.size() ? j : 0]; }
        // The length of the recording the newest one writes over: what the new one has not reached of it is still in the buffer.
        [[nodiscard]] int64_t takeBefore(const uint32_t j) const { return m_takeBefore[j < m_takeBefore.size() ? j : 0]; }
        [[nodiscard]] size_t recorderCount() const { return m_recorders.size(); }
        [[nodiscard]] bool recorderActive(const size_t track) const { return track < m_recorders.size() && m_recorders[track].active; }
        void stopRecorder(const size_t track) { if(track < m_recorders.size()) m_recorders[track].active = false; }
        [[nodiscard]] const MdSampleRecorder::State* recorderState(const size_t track) const { return track < m_recorders.size() && m_recorders[track].active ? &m_recorders[track].rec.state() : nullptr; }
        void clearOwners() { m_owner.fill(0); }

    private:
        std::shared_ptr<MdSampleBank> m_bank = std::make_shared<MdSampleBank>();   // shared by copies of the engine (a session swap)
        TableSource m_source = defaultTableSource();
        std::array<uint32_t, 16> m_takes{};
        std::array<int64_t, 16> m_takeBefore{};
        bool m_allocateOnTrigger = true;
        bool m_provisionOnSelect = false;
        bool m_hostOwnsBank = false;
        uint64_t m_reserved = 0;
        std::vector<Recorder> m_recorders;   // allocated on the first recorder trigger: a recorder carries a 5 KB staging area
        std::array<int, 1024> m_owner{};
    };
}
