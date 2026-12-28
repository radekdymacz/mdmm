#pragma once
// The live master front and the returns plan facade (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) sections 3 and 4, milestone M3).
// ReturnsMasterCandidate stays the isolated raw-plan fixture; the live path splits it: Delay and Reverb are return nodes of the float mix
// graph (fnaMixReturns.h), and what is left of the candidate -- the recovered master EQ and Dynamix, which become master-slot models in
// M7 / M10 -- lives here as LiveMaster. The recovered summing clamp of the candidate (fnaReturnsMasterCandidate.h) is gone from the live
// path: the sum of Main and the returns meets the same counted int24 soft clip as every recovered model input.
#include "fnaDynamixCandidate.h"
#include "fnaMasterEqCandidate.h"
#include "fnaMixBusComp.h"
#include "fnaMixReturns.h"
#include "fnaReturnsMasterCandidate.h"

#include <array>
#include <atomic>
#include <memory>

namespace fna
{
    // The recovered Dynamix as a model of the Comp slot (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, M10): the slot wrapper hands it float blocks of 32 frames
    // (the int24 words of the recovered path scaled to +/-1), it runs the candidate on them, 16 frames of latency like the candidate. A model swap
    // to it restores the settled (silence-warmed) state, not the cold start. The candidate, its warm copy and its controls belong to LiveMaster.
    class DynamixModel final : public MixProcessor
    {
    public:
        using Block = DynamixCandidate::Block;
        DynamixModel(DynamixCandidate* live, const DynamixCandidate* warm, const bool* warmValid, const DynamixCandidate::Controls* controls)
            : m_live(live), m_warm(warm), m_valid(warmValid), m_controls(controls) {}
        bool prepare(double, uint32_t) override { return true; }
        void reset() override
        {
            if(!*m_valid) return;
            *m_live = *m_warm;
            m_live->configure(*m_controls);
        }
        void setParam(uint16_t, float) override {}
        void process(float* l, float* r, const uint32_t n) override
        {
            if(n != DynamixCandidate::blockFrames) { m_failed = true; return; }
            Block in{}, out{};
            for(uint32_t i = 0; i < n; ++i) { in[i][0] = double(l[i]); in[i][1] = double(r[i]); }
            if(!m_live->processBlock(in, out)) { m_failed = true; return; }
            for(uint32_t i = 0; i < n; ++i) { l[i] = float(out[i][0]); r[i] = float(out[i][1]); }
        }
        [[nodiscard]] uint32_t latency() const override { return DynamixCandidate::latencyFrames; }
        [[nodiscard]] bool tailActive() const override { return true; }
        bool takeFailed() { const bool f = m_failed; m_failed = false; return f; }
    private:
        DynamixCandidate* m_live;
        const DynamixCandidate* m_warm;
        const bool* m_valid;
        const DynamixCandidate::Controls* m_controls;
        bool m_failed = false;
    };

    class LiveMaster
    {
    public:
        LiveMaster() = default;
        LiveMaster(const LiveMaster&) = delete;
        LiveMaster& operator=(const LiveMaster&) = delete;

        static constexpr size_t blockFrames = 32;
        static constexpr double wordUnit = 1.0 / MasterEqCandidate::wordScale;   // one PCM24 word as a double: x * wordUnit == x / wordScale bit for bit (a power of two)
        // Gain staging order: MD EQ -> Dynamix -> our own tools (the session's master front: Volume, Foundation, Tone, Resonance, THD) -> our comp. The front is a plain
        // function pointer so this header stays independent of it (null = none, as in the isolated tests).
        using FrontFn = void (*)(void*, float*, float*, uint32_t);
        void setFront(void* context, const FrontFn fn) { m_frontContext = context; m_frontFn = fn; }
        // The master chain's one look-ahead: the Dynamix's (it holds the 16 frames whether on or off; our comp behind it has none).
        static constexpr uint32_t latencyFrames = DynamixCandidate::latencyFrames;
        using Block = DynamixCandidate::Block;

        bool prepare(const double rate, const ReturnsMasterCandidate::Plan& plan, const uint32_t seed, const bool originalStartup)
        {
            if(rate != ReturnsMasterCandidate::sampleRate || (!originalStartup && (seed == 0 || seed > 0x7fffff))) return false;
            if(!m_eq.prepare(rate, plan.eq) || !m_dynamix.configure(plan.dynamix)) return false;
            if(originalStartup) m_dynamix.resetOriginalStartup();
            else if(!m_dynamix.reset(seed)) return false;
            m_plan = plan;
            m_seed = seed;
            m_originalStartup = originalStartup;
            m_ready = {};
            m_warmValid = false;
            // Gain staging: the Dynamix and our comp are two stages in series (Dynamix first), each its own option. The Dynamix holds the chain's one 16-frame
            // latency (Off is Mix 0: the dry path through the same delay); our comp behind it runs without look-ahead, so the latency never changes.
            m_dyn = ProcessorSlot{}; m_comp = ProcessorSlot{};
            m_dyn.setSleepAtMixZero(true); m_comp.setSleepAtMixZero(true);
            if(!m_dyn.prepare(rate, blockFrames, DynamixCandidate::latencyFrames) || !m_comp.prepare(rate, blockFrames, 0)) return false;
            auto dynamix = std::make_unique<DynamixModel>(&m_dynamix, &m_warm, &m_warmValid, &m_plan.dynamix);
            auto bus = std::make_unique<mix::BusCompProcessor>();
            bus->setLookahead(0);
            m_dynModel = dynamix.get(); m_bus = bus.get();
            if(m_dyn.addModel(std::move(dynamix)) == ProcessorSlot::npos || m_comp.addModel(std::move(bus)) == ProcessorSlot::npos) return false;
            applyComp(mix::compDefaults);
            m_prepared = true;
            return true;
        }

        // Validation on copies; the running stages are untouched. Apply before the first frame of a block.
        [[nodiscard]] bool accepts(const ReturnsMasterCandidate::Plan& plan) const
        {
            auto eq = m_eq;
            auto dynamix = m_dynamix;
            return m_prepared && eq.setControls(plan.eq) && dynamix.configure(plan.dynamix);
        }
        bool setPlan(const ReturnsMasterCandidate::Plan& plan)
        {
            if(!accepts(plan)) return false;
            m_eq.setControls(plan.eq);
            m_dynamix.configure(plan.dynamix);
            m_plan = plan;
            return true;
        }

        // Drops state and tails, keeps the latest plan and startup mode.
        void reset()
        {
            m_eq.prepare(ReturnsMasterCandidate::sampleRate, m_plan.eq);
            m_dynamix.configure(m_plan.dynamix);
            if(m_originalStartup) m_dynamix.resetOriginalStartup(); else m_dynamix.reset(m_seed);
            m_ready = {};
            m_dyn.prepare(ReturnsMasterCandidate::sampleRate, blockFrames, DynamixCandidate::latencyFrames);   // clears the dry delay, keeps Mix and the warm copy
            m_comp.prepare(ReturnsMasterCandidate::sampleRate, blockFrames, 0);                                 // clears the bus comp, keeps Mix
        }
        // A new project: the master chain as a freshly prepared one (the Comp slot and the Dynamix slot switched on at Mix 1, then the default comp values), not "keeps Mix" as a new
        // stream does: Set A's Dynamix or comp Mix would otherwise glide into Set B from where A left it (finding 16). No allocation.
        void resetProject()
        {
            if(!m_prepared) return;
            reset();
            m_dyn.resetToFresh(); m_comp.resetToFresh();
            applyComp(mix::compDefaults);
        }
        // After the start-up silence: a copy of the cold-reset Dynamix runs `blocks` blocks of silence and is kept as the state a model swap to Dynamix restores.
        void captureWarm(const size_t blocks)
        {
            auto d = m_dynamix;
            Block silence{}, sink{};
            for(size_t b = 0; b < blocks; ++b) d.processBlock(silence, sink);
            m_warm = d;
            m_warmValid = true;
        }

        // The Comp values (fnaMixMasterFront.h: id order from masterCmpOn). Applied at a block edge. v[0] our comp on, v[1] the Dynamix on (its own stage).
        void applyComp(const std::array<float, mix::compValueCount>& v)
        {
            m_compOn = v[0] != 0.0f;
            m_dynOn = v[1] != 0.0f;
            m_bus->setParam(mix::compChar, v[2]);   // loads the character's threshold, ratio and attack; the explicit values below override them
            m_bus->setParam(mix::compHpf, v[11]);
            m_bus->setParam(mix::compLink, v[4]);
            m_bus->setParam(mix::compVariance, v[5]);
            m_bus->setParam(mix::compThresh, v[6]);
            m_bus->setParam(mix::compRatio, v[7]);
            m_bus->setParam(mix::compAttack, v[8]);
            m_bus->setParam(mix::compRelease, v[9]);
            m_bus->setParam(mix::compMakeup, v[10]);
            // Off is Mix 0 (the dry path; the Dynamix keeps its delay so the reported latency never changes).
            m_dyn.setMix(m_dynOn ? 1.0f : 0.0f);
            m_comp.setMix(m_compOn ? std::clamp(v[3] * 0.01f, 0.0f, 1.0f) : 0.0f);
        }
        // The chain's gain reduction of the last block, dB (>= 0): the Dynamix's own plus our comp's (they work in series).
        [[nodiscard]] float grDb() const { return m_grDb; }

        // One graph block of the summed Main (floats, unclipped). The int24 adapter soft-clips above 0.9 (counted) and the words are
        // floored onto the PCM24 lattice, as the candidate's admission did. False = a stage rejected the block.
        bool processBlock(const float* left, const float* right)
        {
            if(!m_prepared) return false;
            Block equalized{};
            for(size_t n = 0; n < blockFrames; ++n)
            {
                std::array<int32_t, 2> words{};
                const float in[2] = {left[n], right[n]};
                for(size_t ch = 0; ch < 2; ++ch)
                {
                    float v = in[ch];
                    if(!std::isfinite(v)) { v = 0.0f; ++m_nonFinite; }
                    v = mix::int24SoftClip(v, m_clipped);
                    words[ch] = int32_t(std::floor(double(v) * 8388608.0));
                    words[ch] = std::clamp(words[ch], int32_t(-8388608), int32_t(8388607));
                }
                if(m_eqMix == 0.0f && m_eqTarget == 0.0f)
                {
                    // the MD EQ is off: the words pass (x * 2^-23 is x / 2^23 to the bit: a power of two scales the exponent alone; the floor onto the
                    // PCM24 lattice above stays, it is what the candidate's admission did)
                    equalized[n][0] = double(words[0]) * wordUnit;
                    equalized[n][1] = double(words[1]) * wordUnit;
                    continue;
                }
                if(!m_eq.process(words[0], words[1], equalized[n][0], equalized[n][1])) return false;
                if(m_eqMix != 1.0f || m_eqTarget != 1.0f)
                {
                    // the recovered EQ fades in or out over about 5 ms, against the unequalized words
                    m_eqMix = m_eqMix < m_eqTarget ? std::min(m_eqTarget, m_eqMix + m_eqStep) : std::max(m_eqTarget, m_eqMix - m_eqStep);
                    for(size_t ch = 0; ch < 2; ++ch)
                    {
                        const double dry = double(words[ch]) * wordUnit;
                        equalized[n][ch] = dry + (equalized[n][ch] - dry) * double(m_eqMix);
                    }
                }
            }
            std::array<float, blockFrames> l{}, r{};
            float dynGr = 0.0f;
            if(m_dyn.settled())
            {
                // Dynamix on (Mix 1, no fade running): the recovered path on the doubles, as every render before the Comp slot took it.
                if(!m_dynamix.processBlock(equalized, m_ready)) return false;
                dynGr = dynamixReduction(equalized);
                for(size_t n = 0; n < blockFrames; ++n) { l[n] = float(m_ready[n][0]); r[n] = float(m_ready[n][1]); }
            }
            else
            {
                for(size_t n = 0; n < blockFrames; ++n) { l[n] = float(equalized[n][0]); r[n] = float(equalized[n][1]); }
                m_dyn.process(l.data(), r.data(), blockFrames);   // off (the delayed dry), or fading in / out
                if(m_dynOn) dynGr = dynamixReduction(equalized);
                if(m_dynModel->takeFailed()) return false;
            }
            if(m_frontFn) m_frontFn(m_frontContext, l.data(), r.data(), blockFrames);   // our own tools, after the recovered stages
            m_comp.process(l.data(), r.data(), blockFrames);
            for(size_t n = 0; n < blockFrames; ++n) { m_ready[n][0] = double(l[n]); m_ready[n][1] = double(r[n]); }
            m_busFaults += m_bus->takeFaults();
            m_grDb = dynGr + (m_compOn ? m_bus->grDb() : 0.0f);   // Off reports no reduction (the delayed dry is not a compressed copy)
            return true;
        }
        // M45 Delta listen of the Comp slot, our comp (null = off).
        void setDeltaTap(mix::DeltaTap* tap) { m_comp.setDeltaTap(tap); }
        // The Tone slot's md-eq model (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, M7): the recovered EQ stays in this stage and fades in (1) or out (0)
        // over ~5 ms. Fully out it is skipped, so it costs nothing; fading in from out starts it from a clean state. Engine default: in.
        void setEqActive(const bool active)
        {
            const float target = active ? 1.0f : 0.0f;
            if(target == m_eqTarget) return;
            if(active && m_eqMix == 0.0f) m_eq.reset();
            m_eqTarget = target;
        }
        [[nodiscard]] bool eqActive() const { return m_eqTarget == 1.0f; }

        // The block the last processBlock produced (zeros before the first).
        [[nodiscard]] const Block& ready() const { return m_ready; }
        uint32_t takeClipped() { const auto c = m_clipped; m_clipped = 0; return c; }
        uint32_t takeBusFaults() { const auto c = m_busFaults; m_busFaults = 0; return c; }
        uint32_t takeNonFinite() { const auto c = m_nonFinite; m_nonFinite = 0; return c; }

    private:
        // G1: the Dynamix gain reduction from its own detector gain (DynamixCandidate::reductionDb), not the level the block lost: the makeup
        // (OUTG) raised the output above the input, so an input/output difference read 0 dB while the detector was compressing. A near-silent
        // block reports 0 (the cold detector holds its seed gain until signal arrives).
        float dynamixReduction(const Block& in) const
        {
            double a = 0.0;
            for(size_t n = 0; n < blockFrames; ++n) a += in[n][0] * in[n][0] + in[n][1] * in[n][1];
            return a < 1e-6 ? 0.0f : float(m_dynamix.reductionDb());
        }
        MasterEqCandidate m_eq;
        DynamixCandidate m_dynamix, m_warm;
        ProcessorSlot m_dyn, m_comp;
        void* m_frontContext = nullptr;
        FrontFn m_frontFn = nullptr;
        DynamixModel* m_dynModel = nullptr;
        mix::BusCompProcessor* m_bus = nullptr;
        float m_grDb = 0.0f;
        bool m_compOn = true, m_dynOn = false;
        uint32_t m_busFaults = 0;
        bool m_warmValid = false;
        ReturnsMasterCandidate::Plan m_plan{};
        Block m_ready{};
        uint32_t m_seed = 0, m_clipped = 0, m_nonFinite = 0;
        float m_eqMix = 1.0f, m_eqTarget = 1.0f, m_eqStep = 1.0f / 221.0f;
        bool m_originalStartup = false, m_prepared = false;
    };

    // The four-stage raw plan of the candidate applied to the split chain: Delay and Reverb return processors (owned by the graph), the
    // master front, and the Echo feed -- the Delay -> Reverb return send level, echoFeed / 2^23 -- reported to the caller.
    class LiveReturns
    {
    public:
        // The processors are borrowed from the graph and outlive this object while their return stays added.
        bool prepare(DelayReturn* delay, ReverbReturn* reverb, const double rate, const ReturnsMasterCandidate::Plan& plan,
                     const uint32_t seed, const bool originalStartup)
        {
            if(!delay || !reverb) return false;
            ReverbCandidate::Plan own = plan.reverb;
            own.echoFeed = 0;
            if(!m_validator.prepare(rate, own) || !delay->configure(plan.echo) || !reverb->configure(plan.reverb)) return false;
            if(!m_master.prepare(rate, plan, seed, originalStartup)) return false;
            m_delay = delay; m_reverb = reverb;
            m_plan = plan;
            return true;
        }
        // Atomic like the candidate's setPlan: invalid or state-incompatible plans, and mid-block edits, leave every stage intact.
        bool setPlan(const ReturnsMasterCandidate::Plan& plan)
        {
            if(!m_delay) return false;
            ReverbCandidate::Plan own = plan.reverb;
            own.echoFeed = 0;
            if(!m_master.accepts(plan)) return false;
            if(!m_validator.setPlan(own)) return false;
            // Echo's transition restrictions depend on its running state: call it last, nothing after can reject.
            if(!m_delay->setPlan(plan.echo)) { m_validator.setPlan(ownReverb()); return false; }
            m_reverb->setPlan(plan.reverb);
            m_master.setPlan(plan);
            m_plan = plan;
            return true;
        }
        void reset()
        {
            if(!m_delay) return;
            m_delay->reset(); m_reverb->reset(); m_validator.prepare(ReturnsMasterCandidate::sampleRate, ownReverb());
            m_master.reset();
        }
        [[nodiscard]] float echoFeed() const { return float(double(m_plan.reverb.echoFeed) / 8388608.0); }
        [[nodiscard]] const ReturnsMasterCandidate::Plan& plan() const { return m_plan; }
        LiveMaster& master() { return m_master; }
        [[nodiscard]] const LiveMaster& master() const { return m_master; }
        [[nodiscard]] DelayReturn* delay() const { return m_delay; }
        [[nodiscard]] ReverbReturn* reverb() const { return m_reverb; }
    private:
        [[nodiscard]] ReverbCandidate::Plan ownReverb() const { auto p = m_plan.reverb; p.echoFeed = 0; return p; }
        ReverbCandidate m_validator;
        LiveMaster m_master;
        DelayReturn* m_delay = nullptr;
        ReverbReturn* m_reverb = nullptr;
        ReturnsMasterCandidate::Plan m_plan{};
    };
}
