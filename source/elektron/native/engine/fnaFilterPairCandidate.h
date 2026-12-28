#pragma once

#include "fnaFilterAudioCandidate.h"
#include "fnaProfile.h"
#include "fnaFilterControlCandidate.h"

namespace fna
{
    // Isolated 44.1 kHz filter pair. The lower edge consumes two retained UPPER
    // output samples followed by the first 30 current upper samples.
    class FilterPairCandidate
    {
    public:
        using Audio = FilterAudioCandidate::Audio;
        struct Plan
        {
            uint16_t lowerIndex = 0, upperIndex = 0;
            FilterControlCandidate::Plan lower, upper;
        };
        struct State
        {
            // upper.input1/input2 are unused by the upper recurrence.
            FilterAudioCandidate::State lower, upper;
            FilterTransitionCandidate::Triplet lowerStored{}, upperStored{};
            uint16_t lowerPrevious = 0, upperPrevious = 0;
            friend bool operator==(const State& a, const State& b)
            { return a.lower == b.lower && a.upper == b.upper && a.lowerStored == b.lowerStored && a.upperStored == b.upperStored &&
                     a.lowerPrevious == b.lowerPrevious && a.upperPrevious == b.upperPrevious; }
        };

        FilterPairCandidate() { reset(); }
        // Controlled zero state for experiments, not a firmware trigger policy.
        void reset() { seed({}); }
        bool seed(const State& state)
        {
            auto lower = m_lower, upper = m_upper;
            FilterTransitionCandidate lowerTransition(true), upperTransition(false);
            if(!lower.setState(state.lower) || !upper.setState(state.upper) ||
               !lowerTransition.seed(state.lowerPrevious, state.lowerStored) ||
               !upperTransition.seed(state.upperPrevious, state.upperStored)) return false;
            m_lower = lower; m_upper = upper;
            m_lowerTransition = lowerTransition; m_upperTransition = upperTransition;
            return true;
        }
        State state() const
        {
            return {m_lower.state(), m_upper.state(),
                    m_lowerTransition.stored(), m_upperTransition.stored(),
                    m_lowerTransition.previousFrequency(), m_upperTransition.previousFrequency()};
        }

        // TableSource::Original reads the scalar words from the original tables (exact targets);
        // TableSource::Fna uses the inferred scalar generator (original target residuals remain, up to 2 LSB).
        static bool prepare(const std::array<uint16_t, 3>& controls, Plan& output,
                            const TableSource source = TableSource::Fna)
        {
            Plan next;
            if(!FilterControlCandidate::convert(controls, next.lower, next.upper, source)) return false;
            next.lowerIndex = controls[0] / 8;
            next.upperIndex = static_cast<uint16_t>(std::min(2047u, (unsigned(controls[0]) + unsigned(controls[1])) / 8));
            output = next;
            return true;
        }
        bool setPlan(const Plan& plan)
        {
            if(plan.lowerIndex > 2047 || plan.upperIndex > 2047 || !valid(plan.lower) || !valid(plan.upper))
                return false;
            m_plan = plan;
            m_prepared = true;
            return true;
        }

        // A skipped block (a resting chain): the transitions move to this block's plan as processBlock would, the filter history stays as it is.
        bool skipBlock()
        {
            if(!m_prepared) return false;
            auto lowerTransition = m_lowerTransition, upperTransition = m_upperTransition;
            if(!lowerTransition.skipBlock(m_plan.lowerIndex, m_plan.lower.wide) || !upperTransition.skipBlock(m_plan.upperIndex, m_plan.upper.wide)) return false;
            m_lowerTransition = lowerTransition; m_upperTransition = upperTransition;
            return true;
        }

        bool processBlock(const Audio& input, Audio& output)
        {
            if(!m_prepared) return false;
            FNA_LAP_BEGIN(lap);
            for(auto sample : input) if(sample < -8388608 || sample > 8388607) return false;
            // This API carries the prior effective index between blocks. Original
            // upstream publication timing is not established by the isolated gate.
            // The transitions run on copies (a refusal leaves the pair as it was); the audio stages then cannot fail (admitted input, the transitions'
            // own PCM24 frames) and run in place. A settled transition (no delta, the usual block) hands over one frame instead of a 32-frame table:
            // the same values at every n, so the same words (fnaFilterPairCandidateTest "constant frame"), without filling and reading 1 KB of frames.
            auto lowerTransition = m_lowerTransition, upperTransition = m_upperTransition;
            FNA_LAP(lap, fpCopy);
            if(!lowerTransition.beginBlock(m_plan.lowerIndex, m_plan.lower.wide) ||
               !upperTransition.beginBlock(m_plan.upperIndex, m_plan.upper.wide)) return false;
            FilterTransitionCandidate::Frame lowerOne, upperOne;
            const bool lowerConstant = lowerTransition.nextBlockConstant(lowerOne), upperConstant = upperTransition.nextBlockConstant(upperOne);
            Audio lowerInput, upperOutput;
            lowerInput[0] = m_upper.state().out2;   // the two retained upper outputs, before this block
            lowerInput[1] = m_upper.state().out1;
            if(lowerConstant && upperConstant)
            {
                FNA_LAP(lap, fpTransition);
                m_upper.processAdmitted(upperOne, input, upperOutput);
                FNA_LAP(lap, fpUpper);
                for(unsigned n = 2; n < 32; ++n) lowerInput[n] = upperOutput[n - 2];
                m_lower.processAdmitted(lowerOne, lowerInput, output);
                FNA_LAP(lap, fpLower);
                m_lowerTransition = lowerTransition; m_upperTransition = upperTransition;
                return true;
            }
            FilterAudioCandidate::Coefficients lowerFrames, upperFrames;
            if(!lowerConstant && !lowerTransition.nextBlock(lowerFrames)) return false;
            if(!upperConstant && !upperTransition.nextBlock(upperFrames)) return false;
            FNA_LAP(lap, fpTransition);
            if(upperConstant) m_upper.processAdmitted(upperOne, input, upperOutput); else m_upper.processAdmitted(upperFrames, input, upperOutput);
            FNA_LAP(lap, fpUpper);
            for(unsigned n = 2; n < 32; ++n) lowerInput[n] = upperOutput[n - 2];
            if(lowerConstant) m_lower.processAdmitted(lowerOne, lowerInput, output); else m_lower.processAdmitted(lowerFrames, lowerInput, output);
            FNA_LAP(lap, fpLower);
            m_lowerTransition = lowerTransition; m_upperTransition = upperTransition;
            return true;
        }

        // The left and the right pair of a track in one call, the usual settled block (both prepared, admitted input, no transition running on any of the four
        // filters) with the two filters of each stage interleaved in one loop; anything else is the two processBlock calls one after the other (same refusals,
        // same states). Bit-identical to those two calls.
        static bool processBlockStereo(FilterPairCandidate& a, FilterPairCandidate& b, const Audio& inputA, Audio& outputA, const Audio& inputB, Audio& outputB)
        {
            if(a.m_prepared && b.m_prepared)
            {
                bool admitted = true;
                for(auto sample : inputA) admitted = admitted && sample >= -8388608 && sample <= 8388607;
                for(auto sample : inputB) admitted = admitted && sample >= -8388608 && sample <= 8388607;
                if(admitted)
                {
                    auto lowerA = a.m_lowerTransition, upperA = a.m_upperTransition, lowerB = b.m_lowerTransition, upperB = b.m_upperTransition;
                    if(lowerA.beginBlock(a.m_plan.lowerIndex, a.m_plan.lower.wide) && upperA.beginBlock(a.m_plan.upperIndex, a.m_plan.upper.wide) &&
                       lowerB.beginBlock(b.m_plan.lowerIndex, b.m_plan.lower.wide) && upperB.beginBlock(b.m_plan.upperIndex, b.m_plan.upper.wide))
                    {
                        FilterTransitionCandidate::Frame lowerOneA, upperOneA, lowerOneB, upperOneB;
                        const bool constantA = lowerA.nextBlockConstant(lowerOneA) & upperA.nextBlockConstant(upperOneA);
                        const bool constantB = lowerB.nextBlockConstant(lowerOneB) & upperB.nextBlockConstant(upperOneB);
                        if(constantA && constantB)
                        {
                            Audio lowerInputA, lowerInputB, upperOutputA, upperOutputB;
                            lowerInputA[0] = a.m_upper.state().out2; lowerInputA[1] = a.m_upper.state().out1;
                            lowerInputB[0] = b.m_upper.state().out2; lowerInputB[1] = b.m_upper.state().out1;
                            FilterAudioCandidate::processAdmittedPair(a.m_upper, b.m_upper, upperOneA, upperOneB, inputA, upperOutputA, inputB, upperOutputB);
                            for(unsigned n = 2; n < 32; ++n) { lowerInputA[n] = upperOutputA[n - 2]; lowerInputB[n] = upperOutputB[n - 2]; }
                            FilterAudioCandidate::processAdmittedPair(a.m_lower, b.m_lower, lowerOneA, lowerOneB, lowerInputA, outputA, lowerInputB, outputB);
                            a.m_lowerTransition = lowerA; a.m_upperTransition = upperA; b.m_lowerTransition = lowerB; b.m_upperTransition = upperB;
                            return true;
                        }
                    }
                }
            }
            return a.processBlock(inputA, outputA) && b.processBlock(inputB, outputB);
        }

    private:
        static bool valid(const FilterControlCandidate::Plan& plan)
        {
            for(unsigned i = 0; i < 3; ++i)
            {
                if(plan.wide[i] < -FilterTransitionCandidate::wideLimit ||
                   plan.wide[i] > FilterTransitionCandidate::wideLimit ||
                   plan.stored[i] != std::clamp(plan.wide[i], int64_t(-8388608), int64_t(8388607))) return false;
            }
            return true;
        }
        FilterAudioCandidate m_lower{FilterAudioCandidate::Edge::Lower}, m_upper{FilterAudioCandidate::Edge::Upper};
        FilterTransitionCandidate m_lowerTransition{true}, m_upperTransition{false};
        Plan m_plan{};
        bool m_prepared = false;
    };
}
