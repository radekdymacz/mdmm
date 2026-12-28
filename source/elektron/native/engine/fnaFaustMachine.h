#pragma once
// The one adapter that makes every Faust-generated class a Native Groovebox voice machine (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) 2.2;
// how to add one: docs/FAUST-HOWTO.md). A Faust machine is a slot of the Faust block (engine/generated/fnaFaustTable.h, written by
// scripts/fna-machines.mjs from contract/schema/machines.json and the generated class): `FaustMachine<Slot>` reads the slot's knob keys, defaults and note
// law from that table and drives the generated class (engine/generated/fnaFaustDsp.h names it; scripts/fna-faust.sh writes it from engine/machines/<key>.dsp).
// Contract with the .dsp: every knob is an `hslider` 0..127 labelled with its code in lower case; two more sliders `trig` (0/1, raised for the block a note
// starts in) and `vel` (0..127); the outputs are the voice and its amplitude envelope (the "sounding" signal). The generated class is a fixed-size object
// (no allocation after construction), is prepared once at the engine's rate (`init`), cleared at a machine change (`instanceClear`) and computes 32-frame
// blocks. Controls are the engine's 14-bit words (128 * knob), like every positional machine; every slot keeps one `FaustControls` record in the track
// (TrackParameters::mdGndFamily.faust, indexed by slot). Nothing here allocates or runs libm per sample itself.
#include "faust/fnaFaustShell.h"
#include "generated/fnaFaustDsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace fna
{
    // The knob words of one Faust machine (its first knobCount words are used; the rest stay 0).
    struct FaustControls
    {
        std::array<uint16_t, fausttable::knobMax> words{};
        bool operator==(const FaustControls& o) const { return words == o.words; }
        bool operator!=(const FaustControls& o) const { return !(*this == o); }
    };

    // The knob laws every Faust slot shares (control side).
    namespace faustlaw
    {
        inline constexpr size_t maxWord = 16383;
        inline bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        inline bool valid(const size_t slot, const FaustControls& c)
        {
            if(slot >= fausttable::slotCount) return false;
            for(size_t i = 0; i < c.words.size(); ++i) if(c.words[i] > (i < fausttable::slots[slot].knobCount ? maxWord : 0)) return false;
            return true;
        }
        // The slot's first knobCount knobs (0..127, whole numbers) as words; the others are ignored.
        inline bool fromKnobs(const size_t slot, const std::array<double, fausttable::knobMax>& knobs, FaustControls& out)
        {
            if(slot >= fausttable::slotCount || !fausttable::slots[slot].built) return false;
            FaustControls next;
            for(size_t i = 0; i < fausttable::slots[slot].knobCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        inline bool setWord(const size_t slot, FaustControls& c, const size_t index, const uint32_t word)
        {
            if(slot >= fausttable::slotCount || index >= fausttable::slots[slot].knobCount || word > maxWord) return false;
            c.words[index] = uint16_t(word);
            return true;
        }
        // The .dsp's own slider defaults (fnaFaustTable.h; fnaMachineTableTest checks them against the generated class).
        inline FaustControls defaults(const size_t slot)
        {
            FaustControls c;
            if(slot < fausttable::slotCount && fausttable::slots[slot].built)
                for(size_t i = 0; i < fausttable::slots[slot].knobCount; ++i) c.words[i] = uint16_t(uint32_t(fausttable::slots[slot].defaults[i]) * 128);
            return c;
        }
        inline std::array<FaustControls, fausttable::slotCount> defaultSets()
        {
            std::array<FaustControls, fausttable::slotCount> a{};
            for(size_t s = 0; s < a.size(); ++s) a[s] = defaults(s);
            return a;
        }
    }

    template<size_t Slot>
    class FaustMachine
    {
    public:
        using Dsp = typename fausttable::Dsp<Slot>::type;
        using Raw = FaustControls;
        static constexpr const fausttable::Slot& info = fausttable::slots[Slot];
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = info.knobCount;
        static constexpr double stepsPerSemitone = 1.0 / info.noteStep;   // knob steps of the first knob per semitone (the pool's pitch ratio)
        using Block = std::array<float, blockLength>;
        static_assert(parameterCount >= 1 && parameterCount <= fausttable::knobMax, "a Faust machine has 1..8 knobs");

        // The .dsp's own slider defaults, read from a fresh instance (control side; never in a render). The table holds the same numbers.
        static std::array<double, fausttable::knobMax> defaultKnobs()
        {
            Dsp dsp;
            dsp.instanceResetUserInterface();
            Zones zones;
            dsp.buildUserInterface(&zones);
            std::array<double, fausttable::knobMax> out{};
            for(size_t i = 0; i < parameterCount; ++i) { const auto* z = zones.find(info.dspKeys[i]); out[i] = z ? double(z->init) : -1.0; }
            return out;
        }

        FaustMachine() = default;
        FaustMachine(const FaustMachine&) = delete;
        FaustMachine& operator=(const FaustMachine&) = delete;

        bool prepare(const double sampleRate)
        {
            if(sampleRate <= 0 || sampleRate > 192000.0) return false;
            m_dsp.init(int(sampleRate));
            Zones zones;
            m_dsp.buildUserInterface(&zones);
            for(size_t i = 0; i < parameterCount; ++i) { const auto* z = zones.find(info.dspKeys[i]); if(!z) return false; m_knob[i] = z->zone; }
            const auto* trig = zones.find("trig"); const auto* vel = zones.find("vel");
            if(!trig || !vel || m_dsp.getNumOutputs() != 2 || m_dsp.getNumInputs() != 0) return false;
            m_trig = trig->zone; m_vel = vel->zone;
            m_controls = faustlaw::defaults(Slot);
            m_pitchRatio = 1.0;
            init();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // Machine-change initialisation: the recursions restart from silence (deterministic); the controls stay.
        void init()
        {
            m_dsp.instanceClear();
            m_envelope = 0.0f;
            m_pendingTrigger = false;
            m_blocksSinceTrigger = 0;
        }

        // The knob words (128 * knob) and the pool voice's pitch ratio (2^(semitones/12); 1 for the monophonic voice), which moves the first knob.
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !faustlaw::valid(Slot, raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            m_pitchRatio = pitchRatio;
            for(size_t i = 0; i < parameterCount; ++i) *m_knob[i] = FAUSTFLOAT(double(raw.words[i]) / 128.0);
            if(pitchRatio != 1.0) *m_knob[0] = FAUSTFLOAT(double(raw.words[0]) / 128.0 + 12.0 * std::log2(pitchRatio) * stepsPerSemitone);
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the trigger slider is raised for the next block (the .dsp detects the edge), the velocity slider carries the note's velocity.
        void trigger(const float velocity)
        {
            if(!m_prepared) return;
            *m_vel = FAUSTFLOAT(std::clamp(velocity, 0.0f, 1.0f) * 127.0f);
            m_pendingTrigger = true;
            m_blocksSinceTrigger = 0;
        }

        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            *m_trig = m_pendingTrigger ? FAUSTFLOAT(1) : FAUSTFLOAT(0);
            FAUSTFLOAT envelope[blockLength];
            FAUSTFLOAT* outputs[2] = {out.data(), envelope};
            m_dsp.compute(int(blockLength), nullptr, outputs);
            m_pendingTrigger = false;
            m_envelope = float(envelope[blockLength - 1]);
            if(m_blocksSinceTrigger != UINT32_MAX) ++m_blocksSinceTrigger;
            return true;
        }
        // False once the amplitude envelope is down and the note is older than a few blocks: the pool may end the voice.
        [[nodiscard]] bool sounding() const { return m_blocksSinceTrigger < 4 || m_envelope > 1.0e-5f; }
        [[nodiscard]] float envelope() const { return m_envelope; }

    private:
        struct Zone { const char* label; FAUSTFLOAT* zone; FAUSTFLOAT init, min, max; };
        // Collects the sliders the generated class declares (control side).
        class Zones : public faust::UI
        {
        public:
            void addButton(const char* label, FAUSTFLOAT* zone) override { add(label, zone, 0, 0, 1); }
            void addCheckButton(const char* label, FAUSTFLOAT* zone) override { add(label, zone, 0, 0, 1); }
            void addVerticalSlider(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT) override { add(label, zone, init, min, max); }
            void addHorizontalSlider(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT) override { add(label, zone, init, min, max); }
            void addNumEntry(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT) override { add(label, zone, init, min, max); }
            [[nodiscard]] const Zone* find(const char* label) const
            {
                for(size_t i = 0; i < m_count; ++i) if(std::strcmp(m_zones[i].label, label) == 0) return &m_zones[i];
                return nullptr;
            }
        private:
            void add(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max) { if(m_count < m_zones.size()) m_zones[m_count++] = {label, zone, init, min, max}; }
            std::array<Zone, 32> m_zones{};
            size_t m_count = 0;
        };

        Dsp m_dsp;
        std::array<FAUSTFLOAT*, parameterCount> m_knob{};
        FAUSTFLOAT* m_trig = nullptr;
        FAUSTFLOAT* m_vel = nullptr;
        Raw m_controls;
        double m_pitchRatio = 1.0;
        float m_envelope = 0.0f;
        uint32_t m_blocksSinceTrigger = 0;
        bool m_pendingTrigger = false;
        bool m_prepared = false;
    };

    // The largest voice state of the built Faust machines (the engine's voice cell is sized for the largest machine state).
    template<size_t... S> constexpr size_t faustStateBytes(std::index_sequence<S...>) { return std::max({size_t(0), sizeof(FaustMachine<S>)...}); }
    template<size_t... S> constexpr size_t faustStateAlign(std::index_sequence<S...>) { return std::max({size_t(1), alignof(FaustMachine<S>)...}); }
}
