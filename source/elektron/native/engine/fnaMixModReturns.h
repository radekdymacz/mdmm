#pragma once
// Chorus, Flanger and Phaser as return kinds (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, milestone M4). Each is one engine of fx::AuxBus, fixed for the
// life of the return (AuxBus::select: no engine crossfade), so a Return renders exactly what the AUX bus renders for that engine. The AUX
// bus keeps its knob law: RATE DEPTH FDBK FREQ TONE are 0..127, WIDTH and RET are percent. Parameter ids are the knob indices of
// AuxParams, so the three kinds share one id space and the registry rows list only the ones a kind uses.
#include "fnaExtraFx.h"
#include "fnaMixProcessor.h"

#include <array>
#include <atomic>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindChorus = 3;
        inline constexpr uint16_t kindFlanger = 4;
        inline constexpr uint16_t kindPhaser = 5;

        enum ModParam : uint16_t { modRate = 0, modDepth = 1, modFeedback = 2, modFreq = 3, modTone = 4, modWidth = 5, modReturn = 6 };

        // Chorus has no feedback (the AUX law ignores it), so its row leaves FDBK out.
        inline constexpr std::array<ParamSpec, 6> chorusParams{{
            {modRate,  "rate",  0, 127, 40, 6.0f, ParamSpec::Step},
            {modDepth, "depth", 0, 127, 64, 6.0f, ParamSpec::Step},
            {modFreq,  "freq",  0, 127, 64, 6.0f, ParamSpec::Step},
            {modTone,  "tone",  0, 127, 100, 6.0f, ParamSpec::Step},
            {modWidth, "width", 0, 100, 100, 6.0f, ParamSpec::Lin},
            {modReturn, "return", 0, 100, 100, 6.0f, ParamSpec::Lin},
        }};
        inline constexpr std::array<ParamSpec, 7> fullModParams{{
            {modRate,  "rate",  0, 127, 40, 6.0f, ParamSpec::Step},
            {modDepth, "depth", 0, 127, 64, 6.0f, ParamSpec::Step},
            {modFeedback, "feedback", 0, 127, 40, 6.0f, ParamSpec::Step},
            {modFreq,  "freq",  0, 127, 64, 6.0f, ParamSpec::Step},
            {modTone,  "tone",  0, 127, 100, 6.0f, ParamSpec::Step},
            {modWidth, "width", 0, 100, 100, 6.0f, ParamSpec::Lin},
            {modReturn, "return", 0, 100, 100, 6.0f, ParamSpec::Lin},
        }};
    }

    // Works on the graph's 32-frame blocks; n is a multiple of 32, anything past the last whole block is silenced.
    class ModReturn final : public MixProcessor
    {
    public:
        explicit ModReturn(const uint8_t engine) : m_engine(engine) { m_params.engine = engine; }
        bool prepare(const double rate, const uint32_t) override
        {
            m_rate = rate;
            reset();
            return true;
        }
        void reset() override
        {
            m_bus.reset();
            m_bus.select(m_engine);
            m_bus.setParams(m_params);
        }
        void setParam(const uint16_t id, const float value) override
        {
            if(id >= fx::AuxParams::knobs || !std::isfinite(value)) return;
            const float top = id >= mix::modWidth ? 100.0f : 127.0f;
            m_params.p[id] = std::clamp(std::round(value), 0.0f, top);
            m_bus.setParams(m_params);
        }
        void process(float* l, float* r, const uint32_t n) override
        {
            constexpr uint32_t block = fx::AuxBus::block;
            uint32_t base = 0;
            for(; base + block <= n; base += block)
            {
                bool input = false;
                for(uint32_t f = 0; f < block; ++f) input = input || !(std::fabs(l[base + f]) <= 1e-9f) || !(std::fabs(r[base + f]) <= 1e-9f);   // a NaN counts as input: the bus must see it
                std::array<float, block> inL, inR;
                std::copy(l + base, l + base + block, inL.begin());
                std::copy(r + base, r + base + block, inR.begin());
                m_bus.process(inL.data(), inR.data(), l + base, r + base, input, m_rate);
            }
            for(uint32_t f = base; f < n; ++f) l[f] = r[f] = 0.0f;
            if(const auto faults = m_bus.takeFaults()) m_faults.fetch_add(faults, std::memory_order_relaxed);
        }
        [[nodiscard]] bool tailActive() const override { return m_bus.active(); }
        uint32_t takeFaults() { return m_faults.exchange(0, std::memory_order_relaxed); }
    private:
        uint8_t m_engine;
        double m_rate = 44100.0;
        fx::AuxParams m_params{};
        fx::AuxBus m_bus;
        std::atomic<uint32_t> m_faults{0};
    };
}
