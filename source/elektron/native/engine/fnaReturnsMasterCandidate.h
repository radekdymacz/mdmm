#pragma once

#include <cstddef>

#include "fnaEchoCandidate.h"
#include "fnaReverbCandidate.h"
#include "fnaMasterEqCandidate.h"
#include "fnaDynamixCandidate.h"
#include <memory>
#include <utility>

namespace fna
{
    // Isolated raw-plan composition, not a live engine mode or knob converter.
    // See docs/DSP-MD.md (Isolated returns/master host adapter) for scheduling and drain contracts.
    class ReturnsMasterCandidate
    {
    public:
        static constexpr size_t blockFrames = 32;
        static constexpr size_t adapterLatencyFrames = 32;
        static constexpr size_t dynamixLatencyFrames = DynamixCandidate::latencyFrames;
        static constexpr double sampleRate = 44100.0;
        // Dry L/R, Echo send L/R, direct Reverb send L/R; normalized PCM24 range.
        // Original addresses: Echo send = DEL bus X:$0600, direct Reverb = REV bus X:$01c0. The mixer lists
        // its send pairs in the opposite order, so connect it with kMixerBusToReturnsInput
        // (fnaMixerReturnsSeam.h), never by equal index.
        // Admission floors all six host floats onto the PCM24 lattice.
        using Input = std::array<float, 6>;
        using Output = DynamixCandidate::Stereo;
        struct Plan
        {
            EchoCandidate::Controls echo{};
            ReverbCandidate::Plan reverb{};
            MasterEqCandidate::Controls eq{};
            DynamixCandidate::Controls dynamix{};
        };

        // Only prepare allocates. A failed prepare preserves the running object.
        bool prepare(double rate, const Plan& plan, uint32_t detectorRateSeed)
        {
            return prepareState(rate, plan, detectorRateSeed, false);
        }

        // Recover only the compressor's verified cold initialization. Other
        // stages still use caller-owned raw plans; this is not a whole-device boot.
        bool prepareWithOriginalDynamixStartup(double rate, const Plan& plan)
        { return prepareState(rate, plan, 0, true); }

        // Apply before accepting the first input frame of a logical 32-frame block.
        // Invalid, state-incompatible, and mid-block edits leave all live state intact.
        bool setPlan(const Plan& plan)
        {
            if(!m_state || m_state->faulted || m_state->fill != 0) return false;
            auto& s = *m_state;
            auto eq = s.eq;
            auto dynamix = s.dynamix;
            if(!s.reverbValidator.setPlan(plan.reverb) || !eq.setControls(plan.eq) ||
               !dynamix.configure(plan.dynamix)) return false;
            // Echo's transition restrictions depend on its running state. Call it
            // last: nothing after this point can reject the already-validated plan.
            if(!s.echo.setControls(plan.echo)) return false;
            s.reverb.setPlan(plan.reverb);
            s.eq = eq;
            s.dynamix = dynamix;
            s.plan = plan;
            return true;
        }

        // Reset drops queued input/output and tails, retains the latest accepted
        // plan/initialization mode, and starts a new 32-frame input epoch. No allocation.
        bool reset()
        {
            if(!m_state) return false;
            auto& s = *m_state;
            s.echo.prepare(sampleRate, s.plan.echo);
            s.reverb.prepare(sampleRate, s.plan.reverb);
            s.reverbValidator.prepare(sampleRate, s.plan.reverb);
            s.eq.prepare(sampleRate, s.plan.eq);
            s.dynamix.configure(s.plan.dynamix);
            if(s.originalDynamixStartup) s.dynamix.resetOriginalStartup();
            else s.dynamix.reset(s.seed);
            s.input = {}; s.ready = {}; s.fill = 0; s.modulation = 0; s.faulted = false;
            return true;
        }

        // One modulation word for each logical block whose FIRST input frame is
        // in this call; the word is retained across callbacks until the block ends.
        size_t requiredModulationWords(size_t frames) const
        {
            if(!m_state || frames == 0) return 0;
            const size_t first = m_state->fill == 0 ? 0 : blockFrames - m_state->fill;
            return frames > first ? 1 + (frames - 1 - first) / blockFrames : 0;
        }
        // The next 32 output frames (already computed from the last completed input
        // block), valid when bufferedInputFrames() == 0. Lets a block-driven host read
        // output block j+1 right after feeding input block j, so it never has to supply
        // input ahead of the output it consumes. Zeros before the first block.
        const DynamixCandidate::Block* nextOutputBlock() const
        { return m_state && m_state->fill == 0 ? &m_state->ready : nullptr; }
        size_t bufferedInputFrames() const { return m_state ? m_state->fill : 0; }
        bool faulted() const { return m_state && m_state->faulted; }

        // Input and output arrays must not overlap. Validation failures preserve
        // state and output; null buffers are allowed only for zero-length calls.
        bool process(const Input* input, Output* output, size_t frames,
                     const int32_t* modulationWords, size_t modulationCount)
        {
            if(frames && !input) return false;
            return run(input, output, frames, modulationWords, modulationCount);
        }

        // Continue with silent six-bus input for an explicitly chosen frame count.
        // This emits queued audio and evolving tails; there is no finite-tail claim.
        bool drain(Output* output, size_t frames,
                   const int32_t* modulationWords, size_t modulationCount)
        { return run(nullptr, output, frames, modulationWords, modulationCount); }

    private:
        struct State
        {
            EchoCandidate echo;
            ReverbCandidate reverb, reverbValidator;
            MasterEqCandidate eq;
            DynamixCandidate dynamix;
            Plan plan{};
            std::array<Input, blockFrames> input{};
            DynamixCandidate::Block ready{};
            size_t fill = 0;
            int32_t modulation = 0;
            uint32_t seed = 0;
            bool faulted = false, originalDynamixStartup = false;
            uint32_t sumClips = 0;
        };
        bool prepareState(double rate, const Plan& plan, uint32_t detectorRateSeed, bool originalStartup)
        {
            if(rate != sampleRate || (!originalStartup &&
               (detectorRateSeed == 0 || detectorRateSeed > 0x7fffff))) return false;
            auto next = std::make_unique<State>();
            if(!next->echo.prepare(rate, plan.echo) || !next->reverb.prepare(rate, plan.reverb) ||
               !next->reverbValidator.prepare(rate, plan.reverb) || !next->eq.prepare(rate, plan.eq) ||
               !next->dynamix.configure(plan.dynamix)) return false;
            if(originalStartup) next->dynamix.resetOriginalStartup();
            else if(!next->dynamix.reset(detectorRateSeed)) return false;
            next->plan = plan;
            next->seed = detectorRateSeed;
            next->originalDynamixStartup = originalStartup;
            m_state = std::move(next);
            return true;
        }
        bool renderBlock()
        {
            auto& s = *m_state;
            ReverbCandidate::StereoBlock direct{}, echo{}, reverb{};
            for(size_t n = 0; n < blockFrames; ++n)
            {
                direct[n] = {s.input[n][4], s.input[n][5]};
                if(!s.echo.process(s.input[n][2], s.input[n][3], echo[n][0], echo[n][1])) return false;
            }
            if(!s.reverb.processBlock(direct, echo, s.modulation, reverb)) return false;
            DynamixCandidate::Block equalized{};
            for(size_t n = 0; n < blockFrames; ++n)
            {
                std::array<int32_t, 2> summed{};
                for(size_t ch = 0; ch < 2; ++ch)
                {
                    const double raw = double(s.input[n][ch]) + echo[n][ch] + reverb[n][ch];
                    const double sum = std::clamp(raw, -1.0, 8388607.0 / 8388608.0);
                    if(sum != raw) ++s.sumClips;   // the recovered int24 saturation, counted (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) C1)
                    summed[ch] = int32_t(sum * 8388608.0);
                }
                if(!s.eq.process(summed[0], summed[1], equalized[n][0], equalized[n][1])) return false;
            }
            return s.dynamix.processBlock(equalized, s.ready);
        }
        bool run(const Input* input, Output* output, size_t frames,
                 const int32_t* modulationWords, size_t modulationCount)
        {
            if(!m_state || m_state->faulted || (frames && !output) ||
               modulationCount != requiredModulationWords(frames) ||
               (modulationCount && !modulationWords)) return false;
            for(size_t i = 0; i < modulationCount; ++i)
                if(modulationWords[i] < -8388608 || modulationWords[i] > 8388607) return false;
            if(input) for(size_t n = 0; n < frames; ++n) for(float value : input[n])
                if(!std::isfinite(value) || value < -1 || value > float(8388607.0 / 8388608.0)) return false;
            auto& s = *m_state;
            size_t word = 0;
            for(size_t n = 0; n < frames; ++n)
            {
                if(s.fill == 0) s.modulation = modulationWords[word++];
                output[n] = s.ready[s.fill];
                for(size_t bus = 0; bus < 6; ++bus)
                    s.input[s.fill][bus] = input ? float(std::floor(double(input[n][bus]) * 8388608.0) /
                                                         8388608.0) : 0;
                if(++s.fill == blockFrames)
                {
                    s.fill = 0;
                    if(!renderBlock()) { s.faulted = true; return false; }
                }
            }
            return true;
        }
        std::unique_ptr<State> m_state;
    public:
        // Samples the recovered dry + echo + reverb sum saturated since prepare (audio thread writes, any thread may read a stale value).
        [[nodiscard]] uint32_t sumClips() const { return m_state ? m_state->sumClips : 0; }
    };
}
