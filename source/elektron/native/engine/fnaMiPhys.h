#pragma once

// The physical-model machines of the Mutable Instruments pack (docs/MACHINES.md (Mutable Instruments machines ...) 2.4, 2.5; review records docs/machines/rg-*.review.md,
// el-*.review.md): RG-MODAL, RG-STRING, RG-SYMP, RG-FMV (Rings code, 48 kHz) and EL-MODAL, EL-BOWED (Elements code, 32 kHz). The DSP is Emilie Gillet's (MIT),
// vendored byte-identical in engine/third_party/mutable (SOURCE.md there). This header is the adapter's interface and holds no Mutable include: the two
// translation units fnaMiPhysRings.cc and fnaMiPhysElements.cc include the vendored code (their macros and constant names would clash in one unit).
//
// Rate. Rings runs at 48 kHz and Elements at 32 kHz (their time constants, damping laws and envelopes are tuned to it), so each voice renders at its own rate in
// chunks and a fixed 4-point Hermite resampler (miphys::Resampler, no allocation) delivers the 44.1 kHz of the track chain. The latency is two input samples.
//
// Memory. One voice (a Rings or an Elements Part with its 64 KB reverb buffer, the string delay lines, the resonator banks) is about 175 KB: too large for the
// voice cell, and a slot per track and per pool voice would cost tens of MB. The voices therefore borrow a slot from the engine's Pool: `slotCount` slots made
// once at prepare (Engine::prepare), taken at a note (a free slot, else the least recently used one), given back when the tail ends or the voice is destroyed.
// A voice that lost its slot to a newer note goes silent. Nothing allocates in the audio callback.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

namespace fna::miphys
{
    enum class Kind : uint8_t { RgModal, RgString, RgSymp, RgFmv, ElModal, ElBowed };
    constexpr size_t kindCount = 6;
    constexpr bool isRings(const Kind kind) { return kind <= Kind::RgFmv; }

    constexpr size_t blockLength = 32;
    constexpr size_t parameterCount = 8;
    constexpr size_t maxWord = 16383;
    constexpr size_t slotCount = 12;           // simultaneous physical-model voices in one engine
    constexpr size_t implBytes = 200 * 1024;   // room for the larger of the two Parts (checked by static_assert in the two .cc files)

    // Streaming Catmull-Rom (Hermite) resampler from the voice's rate to 44.1 kHz. Pulls its input in chunks through the owner.
    struct Resampler
    {
        float h[4]{};
        float t = 0.0f;
        float ratio = 1.0f;                    // input samples consumed per output sample (source rate / 44100)
        float fifo[32]{};
        size_t fifoPos = 0, fifoLen = 0;
        void reset(const double sourceRate) { *this = Resampler{}; ratio = float(sourceRate / 44100.0); }
    };

    // The per-note parameters the Part functions read (everything normalised 0..1 except the note and the velocity).
    struct Params
    {
        float note = 60.0f;                    // MIDI note (fractional)
        float knob[parameterCount]{};          // the 8 machine knobs, 0..1 (word / 16256)
        float velocity = 1.0f;
        bool trigger = false;                  // a new note starts in the next chunk
        uint64_t gateSamples = 0;              // Elements: the gate length of a new note in input samples
    };

    struct Slot
    {
        alignas(16) std::byte impl[implBytes];
        Resampler resampler;
        const void* owner = nullptr;
        uint64_t lastUsed = 0;
        Kind kind = Kind::RgModal;
        bool used = false;
    };


    // The per-kind DSP, implemented in fnaMiPhysRings.cc and fnaMiPhysElements.cc.
    void ringsInit(void* impl, Kind kind);
    // Renders one input-rate chunk (mono) of at most 32 samples; returns the number of samples.
    size_t ringsChunk(void* impl, Kind kind, Params& params, float* out);
    void elementsInit(void* impl, Kind kind);
    size_t elementsChunk(void* impl, Kind kind, Params& params, float* out);
    constexpr double sourceRate(const Kind kind) { return isRings(kind) ? 48000.0 : 32000.0; }
    // Bytes of the DSP object of each family (for the memory report and the tests).
    size_t ringsBytes();
    size_t elementsBytes();

    class Pool
    {
    public:
        Pool() = default;
        // A copy of the engine (the offline export renders on a copy) gets its own empty slots: the copied voices are blank (PhysSource's copy is a fresh voice).
        Pool(const Pool& other) { if(other.m_slots) prepare(); }
        Pool& operator=(const Pool& other) { if(this != &other) { m_slots.reset(); m_tick = 0; if(other.m_slots) prepare(); } return *this; }
        void prepare()
        {
            if(m_slots) return;
            m_slots = std::make_unique<Slot[]>(slotCount);
        }
        [[nodiscard]] bool prepared() const { return bool(m_slots); }
        [[nodiscard]] static constexpr size_t bytes() { return slotCount * sizeof(Slot); }
        // A slot for `owner` playing `kind`: the one it already holds, a free one, else the least recently used. `fresh` tells that the slot needs its init.
        Slot* acquire(const void* owner, const Kind kind, bool& fresh)
        {
            fresh = false;
            if(!m_slots) return nullptr;
            Slot* best = nullptr;
            for(size_t i = 0; i < slotCount; ++i)
            {
                Slot& s = m_slots[i];
                if(s.owner == owner && s.used) { if(s.kind != kind) fresh = true; s.kind = kind; return &s; }
            }
            for(size_t i = 0; i < slotCount; ++i)
                if(!m_slots[i].used) { best = &m_slots[i]; break; }
            if(!best)
            {
                best = &m_slots[0];
                for(size_t i = 1; i < slotCount; ++i) if(m_slots[i].lastUsed < best->lastUsed) best = &m_slots[i];
            }
            best->owner = owner;
            best->used = true;
            best->kind = kind;
            best->lastUsed = ++m_tick;
            fresh = true;
            return best;
        }
        Slot* lookup(const void* owner)
        {
            if(!m_slots) return nullptr;
            for(size_t i = 0; i < slotCount; ++i) if(m_slots[i].used && m_slots[i].owner == owner) return &m_slots[i];
            return nullptr;
        }
        void release(const void* owner)
        {
            if(!m_slots) return;
            for(size_t i = 0; i < slotCount; ++i)
                if(m_slots[i].owner == owner) { m_slots[i].owner = nullptr; m_slots[i].used = false; }
        }
        uint64_t stamp() { return ++m_tick; }
        void reset() { if(m_slots) for(size_t i = 0; i < slotCount; ++i) { m_slots[i].owner = nullptr; m_slots[i].used = false; } m_tick = 0; }

    private:
        std::unique_ptr<Slot[]> m_slots;
        uint64_t m_tick = 0;
    };

    inline float hermite(const float y0, const float y1, const float y2, const float y3, const float t)
    {
        const float c0 = y1, c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }

    // Renders `frames` frames at 44.1 kHz from the slot's voice (params.trigger is cleared once a chunk has consumed it).
    inline void renderBlock(Slot& slot, Params& params, float* out, const size_t frames)
    {
        Resampler& r = slot.resampler;
        for(size_t i = 0; i < frames; ++i)
        {
            out[i] = hermite(r.h[0], r.h[1], r.h[2], r.h[3], r.t);
            r.t += r.ratio;
            while(r.t >= 1.0f)
            {
                r.t -= 1.0f;
                if(r.fifoPos >= r.fifoLen)
                {
                    r.fifoLen = isRings(slot.kind) ? ringsChunk(slot.impl, slot.kind, params, r.fifo) : elementsChunk(slot.impl, slot.kind, params, r.fifo);
                    r.fifoPos = 0;
                    params.trigger = false;
                }
                r.h[0] = r.h[1]; r.h[1] = r.h[2]; r.h[2] = r.h[3]; r.h[3] = r.fifo[r.fifoPos++];
            }
        }
    }

    // The source of the machine voice (MiMmSource interface, fnaMiMmVoice.h): the knob words, the envelope and the slot. Small; a copy is a blank voice.
    class PhysSource
    {
    public:
        static constexpr size_t parameterCount = miphys::parameterCount;
        static constexpr size_t maxWord = miphys::maxWord;
        static constexpr size_t chainFrames = 16;
        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        // The kind's default knob page (also in contract/schema/machines.json, fnaHostCommand.cpp and web/next/machines.js).
        static constexpr std::array<double, parameterCount> defaultKnobs(const Kind kind)
        {
            switch(kind)
            {
                case Kind::RgModal:  return {64, 40, 70, 60, 50, 90, 64, 100};    // PTCH STRC BRIG DAMP POSN DEC FINE LVL
                case Kind::RgString: return {64, 60, 80, 70, 40, 90, 64, 100};    // PTCH STRC BRIG DAMP POSN DEC FINE LVL
                case Kind::RgSymp:   return {64, 50, 80, 70, 40, 100, 64, 100};   // PTCH STRC BRIG DAMP POSN DEC FINE LVL
                case Kind::RgFmv:    return {64, 60, 70, 60, 40, 90, 64, 100};    // PTCH RATO BRIG DAMP FDBK DEC FINE LVL
                case Kind::ElModal:  return {64, 100, 60, 0, 40, 70, 40, 40};     // PTCH STRK MALL BLOW GEOM BRIG DAMP POSN
                case Kind::ElBowed:  return {64, 80, 60, 30, 50, 70, 40, 70};     // PTCH BOW BTMB STRK GEOM BRIG DAMP HOLD
            }
            return {};
        }
        static Raw defaultControls() { Raw r; fromKnobs(defaultKnobs(Kind::RgModal), r); return r; }
        static Raw defaultControls(const Kind kind) { Raw r; fromKnobs(defaultKnobs(kind), r); return r; }

        PhysSource() = default;
        PhysSource(const PhysSource&) {}
        PhysSource& operator=(const PhysSource&) { release(); m_prepared = false; return *this; }
        ~PhysSource() { release(); }

        void attach(Pool* pool) { m_pool = pool; }
        void setKind(const Kind kind) { m_kind = kind; }
        bool prepare(const double sampleRate) { m_prepared = sampleRate == 44100.0; return m_prepared; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void release() { if(m_pool) m_pool->release(this); m_gate = false; m_env = 0.0f; }
        void init() { release(); m_startPending = false; }
        bool setControls(const Raw& raw, double pitchRatio = 1.0);
        void trigger(float velocity);
        [[nodiscard]] bool sounding() const { return m_gate; }
        bool renderChainBlock(float* out16);

    private:
        Pool* m_pool = nullptr;
        Raw m_controls{};
        Kind m_kind = Kind::RgModal;
        float m_pitch = 0.0f;
        float m_velocity = 1.0f;
        float m_env = 0.0f;
        float m_power = 0.0f;         // smoothed output power
        uint32_t m_age = 0;           // frames since the note
        uint32_t m_quiet = 0;         // consecutive quiet frames
        bool m_gate = false;
        bool m_prepared = false;
        bool m_startPending = false;
    };
}
