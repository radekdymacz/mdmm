#pragma once

// The Plaits noise, physical-modelling and drum engines as Native Groovebox machines (docs/MACHINES.md (Mutable Instruments machines, granular,
// effects and MIDI generators) 2.2 and 6; machine ids 141..147, review records in docs/machines/).
//
//   141 MI-NOIS  plaits::NoiseEngine        filtered clocked noise          (user name "Noise")
//   142 MI-PART  plaits::ParticleEngine     dust-driven resonators          ("Particles")
//   143 MI-STR   plaits::StringEngine       Karplus-Strong strings          ("String")
//   144 MI-MODL  plaits::ModalEngine        struck modal resonator          ("Modal")
//   145 MI-BD    plaits::BassDrumEngine     analog / synthetic bass drum    ("Kick")
//   146 MI-SD    plaits::SnareDrumEngine    analog / synthetic snare        ("Snare")
//   147 MI-HH    plaits::HiHatEngine        two 808-style metal hats        ("Hi-hat")
//
// The DSP is Emilie Gillet's (MIT), vendored byte-identical in engine/third_party/mutable (SOURCE.md there). This file is the adapter, the
// shape of the pilot (fnaMiVa.h): the 8-knob page, a small AD amplitude envelope, the 32-frame block interface of the track chain, a fixed-size
// member buffer for the engine's BufferAllocator. Nothing here allocates after prepare().
//
// Rate. The engines run at the fixed 44.1 kHz of the engine in two 16-frame Plaits blocks per 32-frame block. Their note-to-frequency law carries
// the 47.87 kHz Plaits clock, so the adapter adds 12 * log2(47872.34 / 44100) semitones: every pitch-following frequency is exact at 44.1 kHz.
// What is NOT corrected are the constants that are fixed in Hz or seconds inside the drums and the physical models (the hi-hat's 200 Hz ...
// 10.5 kHz oscillator ratios, the envelope decays of the three drums, the string's DC blocker and stretch). They are expressed per sample at
// 48 kHz, so at 44.1 kHz they land 48/44.1 = 1.088 times lower in frequency (1.46 semitones) and last 1.088 times longer. That drift is recorded
// in each review record and measured in fnaMiPlaitsTest (the kick's decay ratio); it is accepted, not hidden.
//
// Randomness. stmlib::Random is one process-wide state in the vendored code. Each machine owns its own state word: the adapter seeds the
// global from it before a render and takes it back after, so a voice's noise does not depend on any other voice or session (determinism).
//
// Trigger. A note is a rising edge with accent = velocity. The sustaining part of Plaits (the TRIGGER_UNPATCHED flag) is set only for the noise
// and particle engines (a continuous source, enveloped here); the string, the modal resonator and the three drums are struck: they get the
// rising edge only and ring or decay on their own.

#pragma push_macro("TEST")
#ifndef TEST
#define TEST 1
#endif
#include "plaits/dsp/engine/bass_drum_engine.h"
#include "plaits/dsp/engine/hi_hat_engine.h"
#include "plaits/dsp/engine/modal_engine.h"
#include "plaits/dsp/engine/noise_engine.h"
#include "plaits/dsp/engine/particle_engine.h"
#include "plaits/dsp/engine/snare_drum_engine.h"
#include "plaits/dsp/engine/string_engine.h"
#include "stmlib/utils/buffer_allocator.h"
#include "stmlib/utils/random.h"
#pragma pop_macro("TEST")

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    namespace miPlaits
    {
        inline constexpr size_t blockLength = 32;
        inline constexpr size_t plaitsBlock = 16;      // two Plaits blocks per 32-frame block (kMaxBlockSize is 24)
        inline constexpr size_t parameterCount = 8;    // PTCH DEC HARM TIMB MORP ATT|ALT FINE LVL
        inline constexpr size_t maxWord = 16383;
        inline constexpr size_t machineCount = 7;      // the Engine keeps one Raw per machine, indexed by Tag::kind (the order of the list above)

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
    }

    template<class Tag>
    class MiPlaitsMachine
    {
    public:
        static constexpr size_t kind = Tag::kind;   // the index of this machine's Raw in the Engine's miPerc array
        static constexpr size_t blockLength = miPlaits::blockLength;
        static constexpr size_t plaitsBlock = miPlaits::plaitsBlock;
        static constexpr size_t parameterCount = miPlaits::parameterCount;
        static constexpr size_t maxWord = miPlaits::maxWord;
        using Block = std::array<float, blockLength>;

        using Raw = miPlaits::Raw;   // the effective 14-bit words (nominal word = 128 * knob), one per machine parameter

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
        static constexpr std::array<double, parameterCount> defaultKnobs() { return Tag::defaults; }
        static Raw defaultControls()
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw);
            return raw;
        }

        MiPlaitsMachine() = default;
        // The Plaits engine points into this object's buffer and is not copyable: a copy is a fresh, unprepared voice (as MI-VA).
        MiPlaitsMachine(const MiPlaitsMachine&) {}
        MiPlaitsMachine& operator=(const MiPlaitsMachine&) { m_prepared = false; return *this; }

        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_rateSemitones = float(12.0 * std::log2(47872.34 / 44100.0));
            m_controls = defaultControls();
            m_pitchSemitones = 0.0f;
            m_ratio = 1.0;
            init();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // Machine-change initialisation: the engine and the envelope restart from their Init state (deterministic).
        void init()
        {
            stmlib::BufferAllocator allocator(m_buffer, sizeof(m_buffer));
            m_rng = 0x21;
            const uint32_t saved = stmlib::Random::state();
            stmlib::Random::Seed(m_rng);
            m_engine.Init(&allocator);
            m_engine.Reset();
            m_rng = stmlib::Random::state();
            stmlib::Random::Seed(saved);
            m_bufferFree = allocator.free();
            m_env = 0.0f;
            m_attackStep = 0.0f;
            m_attacking = false;
            m_trigger = false;
            m_gate = false;
            m_quiet = 0;
        }
        // Bytes of the member buffer the engine did not take (a test proves the buffer is large enough: it is never zero by accident).
        [[nodiscard]] size_t bufferFree() const { return m_bufferFree; }
        static constexpr size_t bufferBytes = Tag::bufferBytes;

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            if(pitchRatio != m_ratio) { m_ratio = pitchRatio; m_pitchSemitones = pitchRatio == 1.0 ? 0.0f : float(12.0 * std::log2(pitchRatio)); }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the rising edge goes to the engine in the next block; with an attack the envelope ramps up, else it jumps to full scale.
        void trigger(const float velocity = 1.0f)
        {
            if(!m_prepared) return;
            m_accent = std::clamp(velocity, 0.0f, 1.0f);
            if constexpr(Tag::altBlend)
            {   // the sixth knob is the blend with the second output: no attack
                m_attacking = false;
                m_attackStep = 0.0f;
                m_env = 1.0f;
            }
            else
            {
                const float attackKnob = float(m_controls.words[5]) * (1.0f / 128.0f);
                const float attackSeconds = 0.25f * (attackKnob / 127.0f) * (attackKnob / 127.0f);
                const float attackFrames = attackSeconds * 44100.0f;
                m_attacking = attackFrames >= 1.0f;
                m_attackStep = m_attacking ? 1.0f / attackFrames : 0.0f;
                m_env = m_attacking ? 0.0f : 1.0f;
            }
            m_trigger = true;
            m_gate = true;
            m_quiet = 0;
        }
        [[nodiscard]] bool sounding() const { return m_gate; }

        // Renders the next 32 frames. Returns false when the voice is not prepared.
        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            if(!m_gate) { out.fill(0.0f); return true; }
            for(size_t chunk = 0; chunk < blockLength / plaitsBlock; ++chunk) renderChunk(out.data() + chunk * plaitsBlock);
            return true;
        }

        // MiMmSource interface (fnaMiMmVoice.h): one Plaits block of 16 frames at the internal level for the Monomachine track chain; silent when idle.
        static constexpr size_t chainFrames = plaitsBlock;
        bool renderChainBlock(float* out16)
        {
            if(!m_prepared) return false;
            if(!m_gate) { std::fill_n(out16, plaitsBlock, 0.0f); return true; }
            renderChunk(out16);
            return true;
        }

    private:
        // One 16-frame Plaits block with the envelope and level applied; the voice stops rendering when the envelope is down or the engine has been
        // silent for 64 chunks (a struck model's tail decays through that floor long before).
        void renderChunk(float* out)
        {
            const float decayKnob = float(m_controls.words[1]) * (1.0f / 128.0f);
            // 127 holds (the engine's own decay or a drone); 0..126 is 4 ms to 6 s (exponential in the knob)
            const float decayCoefficient = decayKnob >= 126.5f ? 1.0f
                : std::exp(-1.0f / (0.004f * std::pow(1500.0f, decayKnob * (1.0f / 126.0f)) * 44100.0f));
            const float levelKnob = float(m_controls.words[7]) * (1.0f / 128.0f);
            const float gain = Tag::outputGain * (levelKnob / 127.0f);
            const float sixth = float(m_controls.words[5]) * (1.0f / float(maxWord));

            plaits::EngineParameters parameters;
            const float fineKnob = float(m_controls.words[6]) * (1.0f / 128.0f);
            const float noteKnob = float(m_controls.words[0]) * (1.0f / 128.0f);
            float note = Tag::baseNote + (noteKnob - 64.0f) * 0.75f + (fineKnob - 64.0f) * (1.0f / 64.0f) + m_pitchSemitones;
            note = std::clamp(note, 0.0f, 120.0f) + m_rateSemitones;
            parameters.note = note;
            parameters.harmonics = float(m_controls.words[2]) * (1.0f / float(maxWord));
            parameters.timbre = float(m_controls.words[3]) * (1.0f / float(maxWord));
            parameters.morph = float(m_controls.words[4]) * (1.0f / float(maxWord));
            parameters.accent = m_accent;
            parameters.trigger = (m_trigger ? plaits::TRIGGER_RISING_EDGE : 0) | (Tag::unpatched ? plaits::TRIGGER_UNPATCHED : 0);
            m_trigger = false;

            const uint32_t saved = stmlib::Random::state();
            stmlib::Random::Seed(m_rng);
            bool enveloped = false;
            m_engine.Render(parameters, m_raw, m_aux, plaitsBlock, &enveloped);
            m_rng = stmlib::Random::state();
            stmlib::Random::Seed(saved);
            float peak = 0.0f;
            for(size_t i = 0; i < plaitsBlock; ++i)
            {
                if(m_attacking)
                {
                    m_env += m_attackStep;
                    if(m_env >= 1.0f) { m_env = 1.0f; m_attacking = false; }
                }
                else m_env *= decayCoefficient;
                float sample = m_raw[i];
                if constexpr(Tag::altBlend) sample += (m_aux[i] - sample) * sixth;
                const float value = sample * m_env * gain;
                out[i] = value;
                peak = std::max(peak, std::fabs(value));
            }
            if(!m_attacking && m_env < silence) { m_env = 0.0f; m_gate = false; }
            else if(peak < silence) { if(++m_quiet >= quietChunks) m_gate = false; }
            else m_quiet = 0;
        }

        static constexpr float silence = 1.0e-5f;       // -100 dB
        static constexpr uint32_t quietChunks = 128;

        typename Tag::Engine m_engine;
        alignas(16) uint8_t m_buffer[Tag::bufferBytes]{};
        float m_raw[plaitsBlock]{};
        float m_aux[plaitsBlock]{};
        Raw m_controls = defaultControls();
        uint32_t m_rng = 0x21;
        size_t m_bufferFree = 0;
        float m_rateSemitones = 0.0f;
        double m_ratio = 1.0;
        float m_pitchSemitones = 0.0f;
        float m_env = 0.0f;
        float m_attackStep = 0.0f;
        float m_accent = 1.0f;
        uint32_t m_quiet = 0;
        bool m_attacking = false;
        bool m_trigger = false;
        bool m_gate = false;
        bool m_prepared = false;
    };

    // The seven machines: the engine, the PTCH 64 note, the defaults PTCH DEC HARM TIMB MORP ATT|ALT FINE LVL, the trim to the internal level
    // (gain fix 5: the default hit peaks at -24 dBFS at the mix) and the memory the engine takes (a test proves bufferBytes is enough).
    struct MiNoisTag
    {
        static constexpr size_t kind = 0;
        using Engine = plaits::NoiseEngine;
        static constexpr float baseNote = 60.0f, outputGain = 0.606f;
        static constexpr bool unpatched = true, altBlend = false;
        static constexpr size_t bufferBytes = 192;
        static constexpr std::array<double, 8> defaults = {64, 80, 64, 64, 32, 0, 64, 100};
    };
    struct MiPartTag
    {
        static constexpr size_t kind = 1;
        using Engine = plaits::ParticleEngine;
        static constexpr float baseNote = 60.0f, outputGain = 0.211f;
        static constexpr bool unpatched = true, altBlend = false;
        static constexpr size_t bufferBytes = 16640;
        static constexpr std::array<double, 8> defaults = {64, 80, 48, 64, 64, 0, 64, 100};
    };
    struct MiStrTag
    {
        static constexpr size_t kind = 2;
        using Engine = plaits::StringEngine;
        static constexpr float baseNote = 60.0f, outputGain = 1.60f;
        static constexpr bool unpatched = false, altBlend = false;
        static constexpr size_t bufferBytes = 15744;
        static constexpr std::array<double, 8> defaults = {64, 127, 32, 64, 64, 0, 64, 100};
    };
    struct MiModlTag
    {
        static constexpr size_t kind = 3;
        using Engine = plaits::ModalEngine;
        static constexpr float baseNote = 60.0f, outputGain = 0.293f;
        static constexpr bool unpatched = false, altBlend = false;
        static constexpr size_t bufferBytes = 192;
        static constexpr std::array<double, 8> defaults = {64, 127, 64, 64, 64, 0, 64, 100};
    };
    struct MiBdTag
    {
        static constexpr size_t kind = 4;
        using Engine = plaits::BassDrumEngine;
        static constexpr float baseNote = 36.0f, outputGain = 0.863f;
        static constexpr bool unpatched = false, altBlend = true;
        static constexpr size_t bufferBytes = 64;
        static constexpr std::array<double, 8> defaults = {64, 127, 40, 64, 64, 0, 64, 100};
    };
    struct MiSdTag
    {
        static constexpr size_t kind = 5;
        using Engine = plaits::SnareDrumEngine;
        static constexpr float baseNote = 52.0f, outputGain = 0.80f;
        static constexpr bool unpatched = false, altBlend = true;
        static constexpr size_t bufferBytes = 64;
        static constexpr std::array<double, 8> defaults = {64, 127, 64, 64, 64, 0, 64, 100};
    };
    struct MiHhTag
    {
        static constexpr size_t kind = 6;
        using Engine = plaits::HiHatEngine;
        static constexpr float baseNote = 68.0f, outputGain = 0.688f;
        static constexpr bool unpatched = false, altBlend = true;
        static constexpr size_t bufferBytes = 288;
        static constexpr std::array<double, 8> defaults = {64, 127, 64, 64, 64, 0, 64, 100};
    };
    using MiNoisCandidate = MiPlaitsMachine<MiNoisTag>;
    using MiPartCandidate = MiPlaitsMachine<MiPartTag>;
    using MiStrCandidate = MiPlaitsMachine<MiStrTag>;
    using MiModlCandidate = MiPlaitsMachine<MiModlTag>;
    using MiBdCandidate = MiPlaitsMachine<MiBdTag>;
    using MiSdCandidate = MiPlaitsMachine<MiSdTag>;
    using MiHhCandidate = MiPlaitsMachine<MiHhTag>;

    // The seven Raw records the engine keeps per track (indexed by Tag::kind) and their checks.
    using MiPercControls = std::array<miPlaits::Raw, miPlaits::machineCount>;
    inline MiPercControls defaultMiPercControls()
    {
        return {MiNoisCandidate::defaultControls(), MiPartCandidate::defaultControls(), MiStrCandidate::defaultControls(), MiModlCandidate::defaultControls(),
                MiBdCandidate::defaultControls(), MiSdCandidate::defaultControls(), MiHhCandidate::defaultControls()};
    }
    inline bool validMiPercControls(const MiPercControls& controls)
    {
        for(const auto& raw : controls) if(!MiNoisCandidate::validControls(raw)) return false;
        return true;
    }
}
