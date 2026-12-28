#pragma once

// The Plaits synth engines as Native Groovebox machines, ABI ids 129..139 (docs/MACHINES.md, Mutable Instruments machines 2.2, 4.x; pilot MI-VA, fnaMiVa.h):
//   129 MI-VCF  virtual analog with a filter     130 MI-PD   phase distortion         131 MI-TERR wave terrain          132 MI-STRM string machine
//   133 MI-CHIP chiptune                         134 MI-SHAP waveshaping              135 MI-FM   two-operator FM       136 MI-FOF  grain / formant
//   137 MI-ADD  additive                         138 MI-CHRD chord                    139 MI-SWRM swarm
// The DSP is Emilie Gillet's (MIT), vendored byte-identical in engine/third_party/mutable (SOURCE.md there). This file is the adapter, one class template
// over a small traits struct per engine: the 8-knob page, the pitch law, the AD amplitude envelope and the 16-frame block of the MiMmSource interface
// (fnaMiMmVoice.h: the source feeds the Monomachine track chain, which is the default route of every Mutable machine).
//
// Knob page (positional 0..127, like MI-VA but ACC in place of ATT: the chain's amplifier envelope has the attack):
//   PTCH note (+-48 semitones around C4 over the knob)  DEC decay of the engine's own AD envelope (127 holds)  HARM / TIMB / MORP the Plaits harmonics, timbre, morph
//   ACC accent (times the note's velocity)  FINE +-1 semitone  LVL level
//
// Sample rate. Plaits runs at 48 kHz (kCorrectedSampleRate 47872.34 Hz); this engine runs a fixed 44.1 kHz in blocks of 16 (one Plaits block, kMaxBlockSize is 24).
// The engines take a normalised frequency from the note, so the adapter adds 12 * log2(47872.34 / 44100) semitones and the oscillators run at the right pitch;
// fixed-time constants inside an engine (the filter and ensemble corners of VCF, STRM, CHRD) are off by 44.1 / 47.87 (the corners sit 8 % lower), which is the
// accepted strategy of the pilot (docs/MACHINES.md 2.2 option A).
//
// Wavetable data is not vendored (licence rule): the wave terrain engine reads it for its last three terrains and the chord engine for the upper morph range.
// The adapter keeps the controls out of that range (TERR harmonics scaled to the five formula terrains, CHRD morph to the divide-down registrations).
//
// Plaits' own trigger, aux output and LPG are not used (the engines run unpatched: no arpeggiator clock in CHIP, no burst in SWRM); the adapter's AD envelope and the
// track chain envelope them. Nothing here allocates: the engine's BufferAllocator runs over a member buffer.

// stmlib's host-build switch TEST: see fnaMiVa.h.
#pragma push_macro("TEST")
#ifndef TEST
#define TEST 1
#endif
#include "plaits/dsp/engine2/virtual_analog_vcf_engine.h"
#include "plaits/dsp/engine2/phase_distortion_engine.h"
#include "plaits/dsp/engine2/wave_terrain_engine.h"
#include "plaits/dsp/engine2/string_machine_engine.h"
#include "plaits/dsp/engine2/chiptune_engine.h"
#include "plaits/dsp/engine/waveshaping_engine.h"
#include "plaits/dsp/engine/fm_engine.h"
#include "plaits/dsp/engine/grain_engine.h"
#include "plaits/dsp/engine/additive_engine.h"
#include "plaits/dsp/engine/chord_engine.h"
#include "plaits/dsp/engine/swarm_engine.h"
#include "stmlib/utils/buffer_allocator.h"
#pragma pop_macro("TEST")

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The eight knob words (nominal word = 128 * knob), shared by every Plaits synth machine; one per machine is stored in the track parameters.
    struct MiPlaitsRaw
    {
        static constexpr size_t parameterCount = 8;
        std::array<uint16_t, parameterCount> words{};
        bool operator==(const MiPlaitsRaw& o) const { return words == o.words; }
    };

    // Per-engine constants. `trim` brings the engine's default hit to the MD/MM internal level (about -24 dBFS peak through the chain, measured by fnaMiPlaitsSynthTest).
    struct MiVcfTraits  { using Engine = plaits::VirtualAnalogVCFEngine; static constexpr size_t slot = 0; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 1.0f; static constexpr float trim = 1.264f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiPdTraits   { using Engine = plaits::PhaseDistortionEngine;  static constexpr size_t slot = 1; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.7f; static constexpr float trim = 0.752f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    // The wave terrain engine's last three terrains (index 5..7) are wavetable data: harmonics reach index 4.0 at most.
    struct MiTerrTraits { using Engine = plaits::WaveTerrainEngine;      static constexpr size_t slot = 2; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.7f; static constexpr float trim = 0.814f; static constexpr float harmonicsScale = 0.54f; static constexpr float morphScale = 1.0f; };
    struct MiStrmTraits { using Engine = plaits::StringMachineEngine;    static constexpr size_t slot = 3; static constexpr size_t bufferBytes = 8192; static constexpr float gain = 0.8f; static constexpr float trim = 1.81f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiChipTraits { using Engine = plaits::ChiptuneEngine;         static constexpr size_t slot = 4; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.5f; static constexpr float trim = 1.144f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiShapTraits { using Engine = plaits::WaveshapingEngine;      static constexpr size_t slot = 5; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.6f; static constexpr float trim = 1.228f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiFmTraits   { using Engine = plaits::FMEngine;               static constexpr size_t slot = 6; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.6f; static constexpr float trim = 1.0f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiFofTraits  { using Engine = plaits::GrainEngine;            static constexpr size_t slot = 7; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.6f; static constexpr float trim = 1.354f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    struct MiAddTraits  { using Engine = plaits::AdditiveEngine;         static constexpr size_t slot = 8; static constexpr size_t bufferBytes = 512;  static constexpr float gain = 0.8f; static constexpr float trim = 1.0f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };
    // The chord engine fades a wavetable in above morph 0.47; morph is scaled to stay on the divide-down organ / string registrations.
    struct MiChrdTraits { using Engine = plaits::ChordEngine;            static constexpr size_t slot = 9; static constexpr size_t bufferBytes = 2048; static constexpr float gain = 0.8f; static constexpr float trim = 0.913f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 0.46f; };
    struct MiSwrmTraits { using Engine = plaits::SwarmEngine;            static constexpr size_t slot = 10; static constexpr size_t bufferBytes = 8192; static constexpr float gain = 0.5f; static constexpr float trim = 4.09f; static constexpr float harmonicsScale = 1.0f; static constexpr float morphScale = 1.0f; };

    inline constexpr size_t miPlaitsSynthCount = 11;

    template<class Traits> class MiPlaitsSource
    {
    public:
        static constexpr size_t chainFrames = 16;                 // one Plaits block per chain block
        static constexpr size_t parameterCount = MiPlaitsRaw::parameterCount;   // PTCH DEC HARM TIMB MORP ACC FINE LVL
        static constexpr size_t maxWord = 16383;
        static constexpr size_t slot = Traits::slot;
        using Raw = MiPlaitsRaw;

        static bool validControls(const Raw& raw)
        {
            for(const auto word : raw.words) if(word > maxWord) return false;
            return true;
        }
        static bool setWord(Raw& raw, size_t index, uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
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
        // FNA's defaults: C4, a 0.3 s decay, the middle of HARM / TIMB / MORP, full accent, no fine tune, level 100.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 80, 64, 64, 64, 127, 64, 100}; }
        static Raw defaultControls() { Raw raw; fromKnobs(defaultKnobs(), raw); return raw; }

        MiPlaitsSource() = default;
        // The Plaits engine points into this object's buffer and is not copyable: a copy is a fresh, unprepared voice.
        MiPlaitsSource(const MiPlaitsSource&) {}
        MiPlaitsSource& operator=(const MiPlaitsSource&) { m_prepared = false; return *this; }

        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_rateSemitones = float(12.0 * std::log2(47872.34 / 44100.0));
            m_controls = defaultControls();
            m_pitchSemitones = 0.0f;
            init();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // Machine-change initialisation: the engine restarts from its Init state (deterministic).
        void init()
        {
            m_random = 0x2545f491u + uint32_t(Traits::slot);   // the engines draw from stmlib's global generator (SWRM): each voice keeps its own state, so a render is deterministic
            RandomScope random(m_random);
            stmlib::BufferAllocator allocator(m_buffer, sizeof(m_buffer));
            m_engine.Init(&allocator);
            m_engine.Reset();
            m_env = 0.0f;
            m_gate = false;
        }

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            if(pitchRatio != m_ratio) { m_ratio = pitchRatio; m_pitchSemitones = pitchRatio == 1.0 ? 0.0f : float(12.0 * std::log2(pitchRatio)); }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the envelope jumps to full scale; the engine keeps running (free phase).
        void trigger(const float velocity = 1.0f)
        {
            if(!m_prepared) return;
            m_velocity = std::clamp(velocity, 0.0f, 1.0f);
            m_env = 1.0f;
            m_gate = true;
        }
        [[nodiscard]] bool sounding() const { return m_gate; }

        // One Plaits block of 16 frames at the internal level; silent until a trigger and once the envelope has died away.
        bool renderChainBlock(float* out)
        {
            if(!m_prepared) return false;
            if(!m_gate) { std::fill_n(out, chainFrames, 0.0f); return true; }
            const float decayKnob = float(m_controls.words[1]) * (1.0f / 128.0f);
            // 127 holds (a drone until the next note or the end of the pooled voice); 0..126 is 4 ms to 6 s (exponential in the knob)
            const float decayCoefficient = decayKnob >= 126.5f ? 1.0f
                : std::exp(-1.0f / (0.004f * std::pow(1500.0f, decayKnob * (1.0f / 126.0f)) * 44100.0f));
            const float levelKnob = float(m_controls.words[7]) * (1.0f / 128.0f);
            const float accentKnob = float(m_controls.words[5]) * (1.0f / 128.0f);
            const float gain = Traits::gain * Traits::trim * (levelKnob / 127.0f);

            plaits::EngineParameters parameters;
            const float fineKnob = float(m_controls.words[6]) * (1.0f / 128.0f);
            const float noteKnob = float(m_controls.words[0]) * (1.0f / 128.0f);
            float note = 60.0f + (noteKnob - 64.0f) * 0.75f + (fineKnob - 64.0f) * (1.0f / 64.0f) + m_pitchSemitones;
            note = std::clamp(note, 0.0f, 120.0f) + m_rateSemitones;
            parameters.note = note;
            parameters.harmonics = float(m_controls.words[2]) * (Traits::harmonicsScale / float(maxWord));
            parameters.timbre = float(m_controls.words[3]) * (1.0f / float(maxWord));
            parameters.morph = float(m_controls.words[4]) * (Traits::morphScale / float(maxWord));
            parameters.accent = m_velocity * (accentKnob / 127.0f);
            parameters.trigger = plaits::TRIGGER_UNPATCHED;
            bool enveloped = false;
            {
                RandomScope random(m_random);
                m_engine.Render(parameters, m_raw, m_aux, chainFrames, &enveloped);
            }
            for(size_t i = 0; i < chainFrames; ++i)
            {
                m_env *= decayCoefficient;
                out[i] = m_raw[i] * m_env * gain;
            }
            if(m_env < silence) { m_env = 0.0f; m_gate = false; }
            return true;
        }

    private:
        static constexpr float silence = 1.0e-5f;   // -100 dB: the voice stops rendering

        // Swaps a voice's own generator state into stmlib's global one for the duration of a call and restores the global state after.
        struct RandomScope
        {
            explicit RandomScope(uint32_t& own) : m_own(own), m_saved(stmlib::Random::state()) { stmlib::Random::Seed(own); }
            ~RandomScope() { m_own = stmlib::Random::state(); stmlib::Random::Seed(m_saved); }
            uint32_t& m_own;
            uint32_t m_saved;
        };

        typename Traits::Engine m_engine;
        alignas(16) uint8_t m_buffer[Traits::bufferBytes]{};
        float m_raw[chainFrames]{};
        float m_aux[chainFrames]{};
        Raw m_controls = defaultControls();
        float m_rateSemitones = 0.0f;
        double m_ratio = 1.0;
        float m_pitchSemitones = 0.0f;
        float m_env = 0.0f;
        float m_velocity = 1.0f;
        uint32_t m_random = 1;
        bool m_gate = false;
        bool m_prepared = false;
    };

    inline bool validMiSynthControls(const std::array<MiPlaitsRaw, miPlaitsSynthCount>& sets)
    {
        for(const auto& raw : sets) for(const auto word : raw.words) if(word > 16383) return false;
        return true;
    }

    using MiVcfCandidate = MiPlaitsSource<MiVcfTraits>;
    using MiPdCandidate = MiPlaitsSource<MiPdTraits>;
    using MiTerrCandidate = MiPlaitsSource<MiTerrTraits>;
    using MiStrmCandidate = MiPlaitsSource<MiStrmTraits>;
    using MiChipCandidate = MiPlaitsSource<MiChipTraits>;
    using MiShapCandidate = MiPlaitsSource<MiShapTraits>;
    using MiFmCandidate = MiPlaitsSource<MiFmTraits>;
    using MiFofCandidate = MiPlaitsSource<MiFofTraits>;
    using MiAddCandidate = MiPlaitsSource<MiAddTraits>;
    using MiChrdCandidate = MiPlaitsSource<MiChrdTraits>;
    using MiSwrmCandidate = MiPlaitsSource<MiSwrmTraits>;
}
