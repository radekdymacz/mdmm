#pragma once

// WAVE: the wavetable voice (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 7, machine id 109). Independently written FNA code: no MD/MM DSP and no compatibility claim.
// A phase accumulator reads the band-limited level of the track's WaveTable that suits the note (no harmonic above Nyquist), linear inside a frame, and a linear
// crossfade between the two frames around SCAN. SCAN is a normal parameter (the LFOs and step locks move it); SENV adds a scan offset at the start of a note that
// decays with the note, the scan envelope. Mapped across the whole keyboard, no spread limit. 32-frame blocks at the engine's 44.1 kHz.
//
// Knobs (0..127, 14-bit words like every machine here): PTCH tune (64 centre, one semitone a step), DEC decay (127 holds, as MULTI), SCAN frame position, SENV scan
// envelope (64 none, up or down), ATK attack, VEL velocity amount, FINE fine tune (64 centre, one semitone each way), LVL level.
//
// Audio callback rules: the voice allocates nothing, takes no lock, parses nothing. The table is built on the message thread and only read here.

#include "fnaMulti.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    class WaveCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;   // PTCH DEC SCAN SENV ATK VEL FINE LVL
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word); return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) { if(!validKnob(knobs[i])) return false; next.words[i] = uint16_t(uint32_t(knobs[i]) * 128); }
            out = next; return true;
        }
        // PTCH centre, DEC 80 (about 0.3 s; the plan's decay overrides at load), first frame, no scan envelope, no attack, velocity full, no fine tune, level full.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 80, 0, 64, 0, 127, 64, 127}; }
        static Raw defaultControls() { Raw r; fromKnobs(defaultKnobs(), r); return r; }

        bool prepare(const double sampleRate) { if(sampleRate != 44100.0) return false; m_prepared = true; init(); return true; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void init() { m_gate = false; m_env = 0.0f; m_phase = 0.0; m_plan = nullptr; m_table = nullptr; }
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            // SCAN is live: a lock or an LFO moving it changes the frame of the note that sounds
            m_controls = raw; m_ratio = pitchRatio; return true;
        }

        // A note. `plan` may be null or hold no table (the voice is silent). The key is 60 plus the semitones of the pitch ratio; key 60 is middle C (261.63 Hz).
        void trigger(MultiPlan* plan, const float velocity)
        {
            m_gate = false;
            if(!m_prepared || !plan || !plan->wave || plan->wave->frames == 0) return;
            m_plan = plan; m_table = plan->wave.get();
            const double semis = m_ratio == 1.0 ? 0.0 : 12.0 * std::log2(m_ratio);
            const double pitch = 60.0 + semis + (knob(0) - 64.0) + (knob(6) - 64.0) / 64.0;
            const double hz = 440.0 * std::exp2((pitch - 69.0) / 12.0);
            m_increment = hz / 44100.0;
            m_level = WaveTable::levelFor(hz, 44100.0);
            m_size = WaveTable::size(m_level);
            const double amount = knob(5) / 127.0;
            const double vel = std::clamp(double(velocity), 0.0, 1.0);
            m_gain = float((1.0 - amount + amount * vel) * std::pow(10.0, double(plan->gainDb) / 20.0) * (knob(7) / 127.0));
            const double decayKnob = std::clamp(knob(1), 0.0, 127.0);
            const double seconds = decayKnob >= 126.5 ? 8.0 : 0.004 * std::pow(1500.0, decayKnob / 126.0);   // a held note ends after 8 s: a drone stops
            m_decay = float(std::exp(-1.0 / (seconds * 44100.0)));
            m_scanDecay = float(std::exp(-1.0 / (std::min(seconds, 2.0) * 44100.0)));
            m_scanOffset = float((knob(3) - 64.0) / 64.0);
            m_attackStep = 1.0f / float(std::max(32.0, knob(4) / 127.0 * 0.5 * 44100.0));
            m_phase = 0.0; m_env = 1.0f; m_attack = 0.0f; m_gate = true;
        }
        [[nodiscard]] bool sounding() const { return m_gate; }
        // True while this voice reads the table of `plan` (a plan is deleted only when nothing does).
        [[nodiscard]] bool reads(const MultiPlan* plan) const { return m_gate && plan && m_plan == plan; }

        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            if(!m_gate || !m_table) { out.fill(0.0f); return true; }
            const WaveTable& t = *m_table;
            const size_t n = m_size, mask = n - 1;
            const double top = double(t.frames - 1);
            const double base = knob(2) / 127.0;
            for(size_t i = 0; i < blockLength; ++i)
            {
                if(!m_gate) { out[i] = 0.0f; continue; }
                const double position = std::clamp(base + double(m_scanOffset), 0.0, 1.0) * top;
                const size_t f0 = size_t(position), f1 = std::min(f0 + 1, t.frames - 1);
                const float mix = float(position - double(f0));
                const double at = m_phase * double(n);
                const size_t i0 = size_t(at) & mask, i1 = (i0 + 1) & mask;
                const float fr = float(at - std::floor(at));
                const float* a = t.frame(m_level, f0); const float* b = t.frame(m_level, f1);
                const float ya = a[i0] + (a[i1] - a[i0]) * fr, yb = b[i0] + (b[i1] - b[i0]) * fr;
                out[i] = (ya + (yb - ya) * mix) * m_env * std::min(1.0f, m_attack) * m_gain;
                m_phase += m_increment; if(m_phase >= 1.0) m_phase -= std::floor(m_phase);
                m_attack += m_attackStep;
                m_env *= m_decay; m_scanOffset *= m_scanDecay;
                if(m_env < 1.0e-5f) { m_env = 0.0f; m_gate = false; }
            }
            return true;
        }

    private:
        [[nodiscard]] double knob(const size_t i) const { return double(m_controls.words[i]) * (1.0 / 128.0); }

        Raw m_controls = defaultControls();
        const MultiPlan* m_plan = nullptr;
        const WaveTable* m_table = nullptr;
        double m_phase = 0.0, m_increment = 0.0, m_ratio = 1.0;
        size_t m_level = 0, m_size = 2048;
        float m_env = 0.0f, m_decay = 1.0f, m_gain = 1.0f, m_scanOffset = 0.0f, m_scanDecay = 1.0f, m_attack = 1.0f, m_attackStep = 1.0f;
        bool m_gate = false, m_prepared = false;
    };
}
