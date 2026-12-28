#pragma once
// Delay and Reverb as return kinds (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, milestone M3), split out of ReturnsMasterCandidate.
// Each wraps the recovered stage unchanged (EchoCandidate, ReverbCandidate) behind the int24 adapter: the float graph is unclipped, the
// recovered stages work on PCM24 words, so the input is soft-clipped above 0.9 (counted) and floored onto the PCM24 lattice exactly as the
// returns candidate did. The Echo -> Reverb feed of the original is not inside the Reverb any more: it is a send from the Delay return to
// the Reverb return at the recovered level (plan.reverb.echoFeed / 2^23), see LiveReturns. A processor that rejects a block (a
// non-finite or out-of-range sample) zeroes it, resets itself, and counts a fault; the session decides whether a run of faults latches.
// Normal levels (2026-11-01): both are word-scale wraps: the graph's mix-level signal comes in x mixToWord onto the hardware's words and goes out x wordToMix
// (fnaInternalLevel.h; powers of two, so the recovered stages see exactly the words they saw before).
#include "fnaEchoCandidate.h"
#include "fnaMixProcessor.h"
#include "fnaReverbCandidate.h"

#include <array>
#include <atomic>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindDelay = 1;
        inline constexpr uint16_t kindReverb = 2;

        // PCM24 lattice floor of a float in [-1, 1) (the returns candidate's admission rule).
        inline float latticeFloor(const float value)
        {
            return float(std::floor(double(value) * 8388608.0) / 8388608.0);
        }
    }

    class DelayReturn final : public MixProcessor
    {
    public:
        bool prepare(const double rate, const uint32_t) override
        {
            m_rate = rate;
            return m_echo.prepare(rate, m_plan);
        }
        void reset() override { m_echo.prepare(m_rate, m_plan); }
        void setParam(uint16_t, float) override {}
        // Installs a plan and clears the state (the plan may change what setPlan refuses: ring topology). Control side.
        bool configure(const EchoCandidate::Controls& plan)
        {
            if(!m_echo.prepare(m_rate, plan)) return false;
            m_plan = plan;
            return true;
        }
        // A plan accepted at a block boundary only (Echo latches its transitions at its own 32-frame boundary).
        bool setPlan(const EchoCandidate::Controls& plan)
        {
            if(!m_echo.setControls(plan)) return false;
            m_plan = plan;
            return true;
        }
        [[nodiscard]] const EchoCandidate::Controls& plan() const { return m_plan; }
        void process(float* l, float* r, const uint32_t n) override
        {
            for(uint32_t f = 0; f < n; ++f)
            {
                float inL = l[f] * mix::mixToWord, inR = r[f] * mix::mixToWord;
                if(!std::isfinite(inL) || !std::isfinite(inR)) { inL = inR = 0.0f; m_nonFinite.fetch_add(1, std::memory_order_relaxed); }
                inL = mix::latticeFloor(mix::int24SoftClip(inL, m_clipped));
                inR = mix::latticeFloor(mix::int24SoftClip(inR, m_clipped));
                float outL = 0.0f, outR = 0.0f;
                if(!m_echo.process(inL, inR, outL, outR))
                {
                    fault(l, r, f, n);
                    return;
                }
                l[f] = outL * mix::wordToMix; r[f] = outR * mix::wordToMix;
            }
        }
        [[nodiscard]] bool tailActive() const override { return true; }   // the recovered state is quantised and never reaches exact silence
        // Samples soft-clipped at the adapter, faults and non-finite inputs since the last take (audio thread writes, any thread reads).
        uint32_t takeClipped() { const auto c = m_clipped; m_clipped = 0; return c; }
        uint32_t takeFaults() { return m_faults.exchange(0, std::memory_order_relaxed); }
        uint32_t takeNonFinite() { return m_nonFinite.exchange(0, std::memory_order_relaxed); }
    private:
        void fault(float* l, float* r, const uint32_t from, const uint32_t n)
        {
            for(uint32_t f = from; f < n; ++f) l[f] = r[f] = 0.0f;
            m_faults.fetch_add(1, std::memory_order_relaxed);
            reset();
        }
        EchoCandidate m_echo;
        EchoCandidate::Controls m_plan{};
        double m_rate = EchoCandidate::sampleRate;
        uint32_t m_clipped = 0;
        std::atomic<uint32_t> m_faults{0}, m_nonFinite{0};
    };

    // One block of 32 frames per call (the graph's block); n is a multiple of 32, anything past the last whole block is silenced.
    class ReverbReturn final : public MixProcessor
    {
    public:
        bool prepare(const double rate, const uint32_t) override
        {
            m_rate = rate;
            return m_reverb.prepare(rate, m_plan);
        }
        void reset() override { m_reverb.prepare(m_rate, m_plan); }
        void setParam(uint16_t, float) override {}
        // Installs a plan and clears the state (the delay-line lengths of a prepared reverb cannot change through setPlan). Control side.
        bool configure(const ReverbCandidate::Plan& plan)
        {
            auto own = plan;
            own.echoFeed = 0;
            if(!m_reverb.prepare(m_rate, own)) return false;
            m_plan = own;
            return true;
        }
        // The Echo feed lives on the graph edge: the plan keeps echoFeed 0 inside the processor.
        bool setPlan(const ReverbCandidate::Plan& plan)
        {
            auto own = plan;
            own.echoFeed = 0;
            if(!m_reverb.setPlan(own)) return false;
            m_plan = own;
            return true;
        }
        [[nodiscard]] const ReverbCandidate::Plan& plan() const { return m_plan; }
        // The raw modulation word of the next block (ReverbModulationCandidate), set before the graph renders.
        void setModulation(const int32_t word) { m_modulation = word; }
        void process(float* l, float* r, const uint32_t n) override
        {
            ReverbCandidate::StereoBlock direct{}, echo{}, out{};
            uint32_t base = 0;
            for(; base + 32 <= n; base += 32)
            {
                for(uint32_t f = 0; f < 32; ++f)
                {
                    float inL = l[base + f] * mix::mixToWord, inR = r[base + f] * mix::mixToWord;
                    if(!std::isfinite(inL) || !std::isfinite(inR)) { inL = inR = 0.0f; m_nonFinite.fetch_add(1, std::memory_order_relaxed); }
                    direct[f] = {mix::latticeFloor(mix::int24SoftClip(inL, m_clipped)), mix::latticeFloor(mix::int24SoftClip(inR, m_clipped))};
                }
                if(!m_reverb.processBlock(direct, echo, m_modulation, out))
                {
                    for(uint32_t f = base; f < n; ++f) l[f] = r[f] = 0.0f;
                    m_faults.fetch_add(1, std::memory_order_relaxed);
                    reset();
                    return;
                }
                for(uint32_t f = 0; f < 32; ++f) { l[base + f] = out[f][0] * mix::wordToMix; r[base + f] = out[f][1] * mix::wordToMix; }
            }
            for(uint32_t f = base; f < n; ++f) l[f] = r[f] = 0.0f;
        }
        [[nodiscard]] bool tailActive() const override { return true; }
        uint32_t takeClipped() { const auto c = m_clipped; m_clipped = 0; return c; }
        uint32_t takeFaults() { return m_faults.exchange(0, std::memory_order_relaxed); }
        uint32_t takeNonFinite() { return m_nonFinite.exchange(0, std::memory_order_relaxed); }
    private:
        ReverbCandidate m_reverb;
        ReverbCandidate::Plan m_plan{};
        double m_rate = ReverbCandidate::sampleRate;
        int32_t m_modulation = 0;
        uint32_t m_clipped = 0;
        std::atomic<uint32_t> m_faults{0}, m_nonFinite{0};
    };
}
