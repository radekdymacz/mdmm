// PhysSource: the Rings / Elements physical-model machines as a source of the Monomachine track chain (fnaMiPhys.h, fnaMiMmVoice.h).
#include "fnaMiPhys.h"

#include <algorithm>
#include <cmath>

namespace fna::miphys
{
    namespace
    {
        // FNA calibration (MiMmVoice scales a unit-peak source to the MD/MM internal level, the default hit of every kind lands near -24 dBFS after the chain);
        // measured by fnaMiPhysTest with the default knobs and velocity 1.
        constexpr float kindGain[kindCount] = {1.60f, 1.95f, 2.43f, 1.244f, 0.463f, 0.567f};
        constexpr float silencePower = 1.0e-12f;      // -120 dB: below this for 8192 frames the voice is over
        constexpr uint32_t quietFrames = 8192;
        constexpr uint32_t maxFrames = 44100u * 40u;  // a safety fade after 40 s (a held voice is ended by the pool or the next note)
        constexpr float knobScale = 1.0f / 16256.0f;  // word / (127 * 128)
    }

    bool PhysSource::setControls(const Raw& raw, const double pitchRatio)
    {
        if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
        m_controls = raw;
        m_pitch = pitchRatio == 1.0 ? 0.0f : float(12.0 * std::log2(pitchRatio));
        return true;
    }

    void PhysSource::trigger(const float velocity)
    {
        if(!m_prepared || !m_pool) return;
        bool fresh = false;
        Slot* slot = m_pool->acquire(this, m_kind, fresh);
        if(!slot) return;
        if(fresh)
        {
            if(isRings(m_kind)) ringsInit(slot->impl, m_kind); else elementsInit(slot->impl, m_kind);
            slot->resampler.reset(sourceRate(m_kind));
        }
        slot->lastUsed = m_pool->stamp();
        m_velocity = std::clamp(velocity, 0.0f, 1.0f);
        m_env = 1.0f;
        m_age = 0;
        m_quiet = 0;
        m_power = 0.0f;
        m_gate = true;
        m_startPending = true;
    }

    bool PhysSource::renderChainBlock(float* out16)
    {
        std::fill_n(out16, chainFrames, 0.0f);
        if(!m_prepared) return false;
        if(!m_gate || !m_pool) return true;
        Slot* slot = m_pool->lookup(this);
        if(!slot) { m_gate = false; return true; }   // the slot went to a newer voice
        slot->lastUsed = m_pool->stamp();

        const auto k = [this](const size_t i) { return std::min(1.0f, float(m_controls.words[i]) * knobScale); };
        Params params;
        const bool rings = isRings(m_kind);
        float note = 60.0f + (k(0) * 127.0f - 64.0f) * 0.75f + m_pitch;
        if(rings) note += (k(6) * 127.0f - 64.0f) * (1.0f / 64.0f);
        params.note = std::clamp(note, 0.0f, 120.0f);
        for(size_t i = 0; i < parameterCount; ++i) params.knob[i] = k(i);
        params.velocity = m_velocity;
        params.trigger = m_startPending;
        if(m_kind == Kind::ElBowed)
        {
            const float hold = params.knob[7];
            params.gateSamples = hold >= 0.99f ? ~uint64_t(0) : uint64_t(32000.0 * 0.05 * std::pow(120.0, double(hold) * 1.0 / 0.98));
        }
        else params.gateSamples = 32000u * 12u / 100u;   // 0.12 s strike gate (Elements modal)
        renderBlock(*slot, params, out16, chainFrames);
        m_startPending = params.trigger;

        // Rings: DEC is an extra decay on top of the resonator's own (4 ms to 6 s, 127 holds). Elements: none, the damping and the gate end the sound.
        float coefficient = 1.0f;
        float gain = kindGain[size_t(m_kind)];
        if(rings)
        {
            const float dec = params.knob[5] * 127.0f;
            if(dec < 126.5f) coefficient = std::exp(-1.0f / (0.004f * std::pow(1500.0f, dec * (1.0f / 126.0f)) * 44100.0f));
            gain *= params.knob[7] * (127.0f / 127.0f) * m_velocity;
        }
        float power = m_power;
        for(size_t i = 0; i < chainFrames; ++i)
        {
            m_env *= coefficient;
            const float v = out16[i] * m_env * gain;
            out16[i] = v;
            power += (v * v - power) * 0.001f;
        }
        m_power = power;
        m_age += uint32_t(chainFrames);
        if(m_env < 1.0e-5f || m_age > maxFrames) { m_gate = false; m_pool->release(this); return true; }
        if(m_age > 2048u && power < silencePower) { m_quiet += uint32_t(chainFrames); if(m_quiet >= quietFrames) { m_gate = false; m_pool->release(this); } }
        else m_quiet = 0;
        return true;
    }
}
