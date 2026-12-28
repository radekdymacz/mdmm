#pragma once

// MI-VA: the Mutable Instruments Plaits virtual analog engine as a Native Groovebox machine (docs/DSP-MD.md (MI-VA: the Plaits virtual analog engine as a machine)).
//
// The DSP is Emilie Gillet's plaits::VirtualAnalogEngine (MIT), vendored byte-identical in engine/third_party/mutable
// (see SOURCE.md there). This file is the adapter: knob mapping, a small AD amplitude envelope, the 32-frame block interface of the
// track chain and a fixed-size state. Nothing here allocates: the engine's BufferAllocator runs over a member buffer.
//
// Sample rate. Plaits runs at 48 kHz (kCorrectedSampleRate 47872.34 Hz in NoteToFrequency) in blocks of 12; this engine runs a fixed
// 44.1 kHz in blocks of 32. The only rate dependence of the virtual analog engine is the note-to-normalised-frequency law, so the adapter
// adds 12 * log2(47872.34 / 44100) semitones to the note and the oscillators run at exactly the right frequency for 44.1 kHz. Everything
// else in the engine is per-sample or per-block normalised (the parameter interpolators glide over the block that is rendered), so
// the only drift is that a block is 16 instead of 12 samples (a glide lasts 16/44100 s instead of 12/48000 s, about 45 % longer).
// The adapter renders each 32-frame block as two 16-frame Plaits blocks (the engine accepts any size up to kMaxBlockSize = 24).
//
// Plaits' own trigger, accent and aux output do not take part: the virtual analog engine ignores trigger and accent, and its enveloping
// is done by the Plaits voice (LPG), which this machine replaces with the adapter's AD envelope; the track chain follows.

// stmlib has a host-build switch, TEST: without it its dsp helpers (Clip16, Sqrt) are ARM Cortex-M inline assembly that does not compile for
// WebAssembly. The vendored sources stay unchanged; the switch is set here, around the include only, and in engine/CMakeLists.txt for the two
// vendored .cc files, so every translation unit sees the same inline definitions.
#pragma push_macro("TEST")
#ifndef TEST
#define TEST 1
#endif
#include "plaits/dsp/engine/virtual_analog_engine.h"
#include "stmlib/utils/buffer_allocator.h"
#pragma pop_macro("TEST")

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    class MiVaCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t plaitsBlock = 16;                 // two Plaits blocks per 32-frame block (kMaxBlockSize is 24)
        static constexpr size_t parameterCount = 8;               // PTCH DEC HARM TIMB MORP ATT FINE LVL
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;

        // The effective 14-bit words (nominal word = 128 * knob), one per machine parameter, like the positional laws of the other machines.
        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };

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
        // FNA's defaults: C4, a 0.3 s decay, unison, the middle of TIMBRE and MORPH, no attack, no fine tune, level 100.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 80, 64, 64, 64, 0, 64, 100}; }
        static Raw defaultControls()
        {
            Raw raw;
            fromKnobs(defaultKnobs(), raw);
            return raw;
        }

        MiVaCandidate() = default;
        // The Plaits engine points into this object's buffer and is not copyable. A copy is therefore a fresh, unprepared voice (the engine
        // prepares it before use, as for every machine at its first trigger); the pool and the session reset paths only copy blank voices.
        MiVaCandidate(const MiVaCandidate&) {}
        MiVaCandidate& operator=(const MiVaCandidate&) { m_prepared = false; return *this; }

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

        // Machine-change initialisation: the oscillators and the envelope restart from their Init state (deterministic).
        void init()
        {
            stmlib::BufferAllocator allocator(m_buffer, sizeof(m_buffer));
            m_engine.Init(&allocator);
            m_engine.Reset();
            m_env = 0.0f;
            m_attackStep = 0.0f;
            m_attacking = false;
            m_trigger = false;
            m_gate = false;
        }

        // The pitch ratio of a pooled voice (2^(semitones/12), 1 for the monophonic voice).
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            if(pitchRatio != m_ratio) { m_ratio = pitchRatio; m_pitchSemitones = pitchRatio == 1.0 ? 0.0f : float(12.0 * std::log2(pitchRatio)); }
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the attack starts (or, with no attack, the envelope jumps to full scale); the oscillators keep running (free phase).
        void trigger(const float velocity = 1.0f)
        {
            if(!m_prepared) return;
            m_accent = std::clamp(velocity, 0.0f, 1.0f);
            const float attackKnob = float(m_controls.words[5]) * (1.0f / 128.0f);
            const float attackSeconds = 0.25f * (attackKnob / 127.0f) * (attackKnob / 127.0f);
            const float attackFrames = attackSeconds * 44100.0f;
            m_attacking = attackFrames >= 1.0f;
            m_attackStep = m_attacking ? 1.0f / attackFrames : 0.0f;
            m_env = m_attacking ? 0.0f : 1.0f;
            m_trigger = true;
            m_gate = true;
        }
        [[nodiscard]] bool sounding() const { return m_env > silence; }

        // Renders the next 32 frames. Returns false when the voice is not prepared.
        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            if(!m_gate)
            {
                out.fill(0.0f);
                return true;
            }
            for(size_t chunk = 0; chunk < blockLength / plaitsBlock; ++chunk) renderChunk(out.data() + chunk * plaitsBlock);
            if(!m_attacking && m_env < silence) { m_env = 0.0f; m_gate = false; }   // a finished note stops rendering until the next trigger
            return true;
        }

        // MiMmSource interface (docs/MACHINES.md, Mutable Instruments machines): the voice as a source for the Monomachine track chain. One Plaits block
        // of 16 frames at the internal level of an MD/MM track (the engine's own AD envelope included; the chain's amplifier envelope follows). Silent until a trigger.
        static constexpr size_t chainFrames = plaitsBlock;
        bool renderChainBlock(float* out16)
        {
            if(!m_prepared) return false;
            if(!m_gate) { std::fill_n(out16, plaitsBlock, 0.0f); return true; }
            renderChunk(out16);
            if(!m_attacking && m_env < silence) { m_env = 0.0f; m_gate = false; }
            return true;
        }

    private:
        // One Plaits block of 16 frames with the envelope and level applied.
        void renderChunk(float* out)
        {
            const float decayKnob = float(m_controls.words[1]) * (1.0f / 128.0f);
            // 127 holds (a drone until the next note or the end of the pooled voice); 0..126 is 4 ms to 6 s (exponential in the knob)
            const float decayCoefficient = decayKnob >= 126.5f ? 1.0f
                : std::exp(-1.0f / (0.004f * std::pow(1500.0f, decayKnob * (1.0f / 126.0f)) * 44100.0f));
            const float levelKnob = float(m_controls.words[7]) * (1.0f / 128.0f);
            const float gain = outputGain * (levelKnob / 127.0f);

            plaits::EngineParameters parameters;
            const float fineKnob = float(m_controls.words[6]) * (1.0f / 128.0f);
            const float noteKnob = float(m_controls.words[0]) * (1.0f / 128.0f);
            float note = 60.0f + (noteKnob - 64.0f) * 0.75f + (fineKnob - 64.0f) * (1.0f / 64.0f) + m_pitchSemitones;
            note = std::clamp(note, 0.0f, 120.0f) + m_rateSemitones;
            parameters.note = note;
            parameters.harmonics = float(m_controls.words[2]) * (1.0f / float(maxWord));
            parameters.timbre = float(m_controls.words[3]) * (1.0f / float(maxWord));
            parameters.morph = float(m_controls.words[4]) * (1.0f / float(maxWord));
            parameters.accent = m_accent;
            parameters.trigger = m_trigger ? (plaits::TRIGGER_RISING_EDGE | plaits::TRIGGER_UNPATCHED) : plaits::TRIGGER_UNPATCHED;
            m_trigger = false;
            bool enveloped = false;
            m_engine.Render(parameters, m_raw, m_aux, plaitsBlock, &enveloped);
            for(size_t i = 0; i < plaitsBlock; ++i)
            {
                if(m_attacking)
                {
                    m_env += m_attackStep;
                    if(m_env >= 1.0f) { m_env = 1.0f; m_attacking = false; }
                }
                else m_env *= decayCoefficient;
                out[i] = m_raw[i] * m_env * gain;
            }
        }

        static constexpr float silence = 1.0e-5f;       // -100 dB: the voice stops rendering
        static constexpr float outputGain = 0.8f;       // plaits.cc registers this engine with out_gain 0.8

        plaits::VirtualAnalogEngine m_engine;
        // temp_buffer_ (kMaxBlockSize floats) is the only allocation the engine makes; 256 bytes leaves room.
        alignas(16) uint8_t m_buffer[256]{};
        float m_raw[plaitsBlock]{};
        float m_aux[plaitsBlock]{};
        Raw m_controls = defaultControls();
        float m_rateSemitones = 0.0f;
        double m_ratio = 1.0;
        float m_pitchSemitones = 0.0f;
        float m_env = 0.0f;
        float m_attackStep = 0.0f;
        float m_accent = 1.0f;
        bool m_attacking = false;
        bool m_trigger = false;
        bool m_gate = false;
        bool m_prepared = false;
    };
}
