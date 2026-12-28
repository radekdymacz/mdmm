#pragma once

#include "fnaFilterTransitionCandidate.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace fna
{
    // Independent original-derived edge recurrence at a 32-frame boundary.
    // Caller supplies coefficients and original-domain PCM24. No control design,
    // inter-edge bridge, host buffering or firmware lifecycle is implied here.
    class FilterAudioCandidate
    {
    public:
        enum class Edge { Upper, Lower };
        using Coefficients = std::array<FilterTransitionCandidate::Frame, 32>;
        using Audio = std::array<int32_t, 32>;
        struct State
        {
            int32_t out1 = 0, out2 = 0;
            uint32_t outFraction = 0;
            int32_t mid1 = 0, mid2 = 0;
            uint32_t midFraction = 0;
            int32_t input1 = 0, input2 = 0;
            friend bool operator==(const State& a, const State& b)
            { return a.out1 == b.out1 && a.out2 == b.out2 && a.outFraction == b.outFraction && a.mid1 == b.mid1 && a.mid2 == b.mid2 &&
                     a.midFraction == b.midFraction && a.input1 == b.input1 && a.input2 == b.input2; }
        };

        explicit FilterAudioCandidate(Edge edge) : m_edge(edge) {}
        const State& state() const { return m_state; }
        void reset() { m_state = {}; }
        bool setState(const State& state)
        {
            if(!validWord(state.out1) || !validWord(state.out2) ||
               !validWord(state.mid1) || !validWord(state.mid2) ||
               !validWord(state.input1) || !validWord(state.input2) ||
               state.outFraction >= fractionScale || state.midFraction >= fractionScale)
                return false;
            m_state = state;
            return true;
        }

        // Admission is atomic: reject an entire malformed block before changing
        // either state or output. In-place input/output is supported.
        bool processBlock(const Coefficients& coefficients, const Audio& input, Audio& output)
        {
            if(m_edge != Edge::Upper && m_edge != Edge::Lower) return false;
            for(unsigned n = 0; n < 32; ++n)
            {
                if(!validWord(input[n]) || !validWord(coefficients[n].middle)) return false;
                for(auto c : coefficients[n].coefficients) if(!validWord(c)) return false;
            }
            auto next = m_state;
            int64_t outputAccumulator = int64_t(next.out1) * fractionScale + next.outFraction;
            int64_t middleAccumulator = int64_t(next.mid1) * fractionScale + next.midFraction;
            for(unsigned n = 0; n < 32; ++n)
            {
                const auto& c = coefficients[n];
                const auto sample = input[n];
                const int64_t feedback2 = c.coefficients[0], feedback1 = c.coefficients[1];
                const int64_t forward = c.coefficients[2], middle = c.middle;
                int32_t mid;
                if(m_edge == Edge::Upper)
                {
                    outputAccumulator += 2 * (feedback2 * next.out2 + feedback1 * next.out1 + forward * next.mid2);
                    middleAccumulator += 2 * (feedback2 * next.mid2 + feedback1 * next.mid1 + forward * sample);
                    mid = sampleWord(middleAccumulator);
                }
                else
                {
                    middleAccumulator += 2 * (feedback2 * next.mid2 + 2 * feedback1 * next.mid1 +
                        forward * next.input2 + middle * next.input1 + forward * sample);
                    mid = sampleWord(middleAccumulator);
                    outputAccumulator += 2 * (feedback2 * next.out2 + 2 * feedback1 * next.out1 +
                        forward * next.mid2 + middle * next.mid1 + forward * mid);
                    next.input2 = next.input1;
                    next.input1 = sample;
                }
                const auto out = sampleWord(outputAccumulator);
                next.out2 = next.out1;
                next.out1 = out;
                next.mid2 = next.mid1;
                next.mid1 = mid;
                output[n] = out;
            }
            next.outFraction = savedFraction(outputAccumulator);
            next.midFraction = savedFraction(middleAccumulator);
            m_state = next;
            return true;
        }

        // The same recurrence as processBlock for a caller that has already admitted the input and produced the coefficients itself (the pair's
        // transitions, always PCM24 words): no per-frame checks, the edge chosen once per block, bit-identical output and state (M52).
        void processAdmitted(const Coefficients& coefficients, const Audio& input, Audio& output)
        {
            const auto at = [&](unsigned n) -> const FilterTransitionCandidate::Frame& { return coefficients[n]; };
            if(m_edge == Edge::Upper) run<true>(at, input, output); else run<false>(at, input, output);
        }
        // The same with one frame for the whole block (a settled transition, FilterTransitionCandidate::nextBlockConstant): the recurrence reads the
        // same coefficient values at every n, so output and state are those of the 32-frame table filled with that frame (2026-10-31).
        void processAdmitted(const FilterTransitionCandidate::Frame& constant, const Audio& input, Audio& output)
        {
            const auto at = [&](unsigned) -> const FilterTransitionCandidate::Frame& { return constant; };
            if(m_edge == Edge::Upper) run<true>(at, input, output); else run<false>(at, input, output);
        }

        // Two filters of the same edge, one constant frame each, in one loop (the left and the right filter of a track): the two serial recurrences are
        // independent, so the CPU overlaps their multiply chains. Each lane does what processAdmitted does for it, to the bit (output and state).
        static void processAdmittedPair(FilterAudioCandidate& a, FilterAudioCandidate& b,
                                        const FilterTransitionCandidate::Frame& frameA, const FilterTransitionCandidate::Frame& frameB,
                                        const Audio& inputA, Audio& outputA, const Audio& inputB, Audio& outputB)
        {
            if(a.m_edge != b.m_edge)
            {
                a.processAdmitted(frameA, inputA, outputA);
                b.processAdmitted(frameB, inputB, outputB);
                return;
            }
            if(a.m_edge == Edge::Upper) runPair<true>(a, b, frameA, frameB, inputA, outputA, inputB, outputB);
            else runPair<false>(a, b, frameA, frameB, inputA, outputA, inputB, outputB);
        }

    private:
        // One frame of run(): the same statements for one lane.
        template<bool Upper>
        static inline int32_t laneStep(State& next, int64_t& outputAccumulator, int64_t& middleAccumulator,
                                       const FilterTransitionCandidate::Frame& c, const int32_t sample)
        {
            const int64_t feedback2 = c.coefficients[0], feedback1 = c.coefficients[1];
            const int64_t forward = c.coefficients[2], middle = c.middle;
            int32_t mid;
            if constexpr(Upper)
            {
                outputAccumulator += 2 * (feedback2 * next.out2 + feedback1 * next.out1 + forward * next.mid2);
                middleAccumulator += 2 * (feedback2 * next.mid2 + feedback1 * next.mid1 + forward * sample);
                mid = sampleWord(middleAccumulator);
            }
            else
            {
                middleAccumulator += 2 * (feedback2 * next.mid2 + 2 * feedback1 * next.mid1 +
                    forward * next.input2 + middle * next.input1 + forward * sample);
                mid = sampleWord(middleAccumulator);
                outputAccumulator += 2 * (feedback2 * next.out2 + 2 * feedback1 * next.out1 +
                    forward * next.mid2 + middle * next.mid1 + forward * mid);
                next.input2 = next.input1;
                next.input1 = sample;
            }
            const auto out = sampleWord(outputAccumulator);
            next.out2 = next.out1;
            next.out1 = out;
            next.mid2 = next.mid1;
            next.mid1 = mid;
            return out;
        }

        template<bool Upper>
        static void runPair(FilterAudioCandidate& a, FilterAudioCandidate& b,
                            const FilterTransitionCandidate::Frame& frameA, const FilterTransitionCandidate::Frame& frameB,
                            const Audio& inputA, Audio& outputA, const Audio& inputB, Audio& outputB)
        {
            State nextA = a.m_state, nextB = b.m_state;
            int64_t outA = int64_t(nextA.out1) * fractionScale + nextA.outFraction;
            int64_t midA = int64_t(nextA.mid1) * fractionScale + nextA.midFraction;
            int64_t outB = int64_t(nextB.out1) * fractionScale + nextB.outFraction;
            int64_t midB = int64_t(nextB.mid1) * fractionScale + nextB.midFraction;
            for(unsigned n = 0; n < 32; ++n)
            {
                const int32_t sampleA = inputA[n], sampleB = inputB[n];   // read before either output is written (in place is allowed)
                const int32_t resultA = laneStep<Upper>(nextA, outA, midA, frameA, sampleA);
                const int32_t resultB = laneStep<Upper>(nextB, outB, midB, frameB, sampleB);
                outputA[n] = resultA;
                outputB[n] = resultB;
            }
            nextA.outFraction = savedFraction(outA);
            nextA.midFraction = savedFraction(midA);
            nextB.outFraction = savedFraction(outB);
            nextB.midFraction = savedFraction(midB);
            a.m_state = nextA;
            b.m_state = nextB;
        }

        template<bool Upper, class FrameAt>
        void run(const FrameAt& frameAt, const Audio& input, Audio& output)
        {
            State next = m_state;
            int64_t outputAccumulator = int64_t(next.out1) * fractionScale + next.outFraction;
            int64_t middleAccumulator = int64_t(next.mid1) * fractionScale + next.midFraction;
            for(unsigned n = 0; n < 32; ++n)
            {
                const auto& c = frameAt(n);
                const auto sample = input[n];
                const int64_t feedback2 = c.coefficients[0], feedback1 = c.coefficients[1];
                const int64_t forward = c.coefficients[2], middle = c.middle;
                int32_t mid;
                if constexpr(Upper)
                {
                    outputAccumulator += 2 * (feedback2 * next.out2 + feedback1 * next.out1 + forward * next.mid2);
                    middleAccumulator += 2 * (feedback2 * next.mid2 + feedback1 * next.mid1 + forward * sample);
                    mid = sampleWord(middleAccumulator);
                }
                else
                {
                    middleAccumulator += 2 * (feedback2 * next.mid2 + 2 * feedback1 * next.mid1 +
                        forward * next.input2 + middle * next.input1 + forward * sample);
                    mid = sampleWord(middleAccumulator);
                    outputAccumulator += 2 * (feedback2 * next.out2 + 2 * feedback1 * next.out1 +
                        forward * next.mid2 + middle * next.mid1 + forward * mid);
                    next.input2 = next.input1;
                    next.input1 = sample;
                }
                const auto out = sampleWord(outputAccumulator);
                next.out2 = next.out1;
                next.out1 = out;
                next.mid2 = next.mid1;
                next.mid1 = mid;
                output[n] = out;
            }
            next.outFraction = savedFraction(outputAccumulator);
            next.midFraction = savedFraction(middleAccumulator);
            m_state = next;
        }

        static constexpr int64_t wordScale = int64_t(1) << 23;
        static constexpr int64_t fractionScale = int64_t(1) << 24;
        static bool validWord(int32_t value) { return value >= -wordScale && value < wordScale; }
        static int32_t sampleWord(int64_t accumulator)
        {
            const int64_t floored = accumulator >> 24;   // arithmetic shift = floor(accumulator / 2^24)
            return static_cast<int32_t>(std::clamp(floored, -wordScale, wordScale - 1));
        }
        static uint32_t savedFraction(int64_t accumulator)
        {
            constexpr int64_t stateLimit = int64_t(1) << 47;
            return static_cast<uint32_t>(static_cast<uint64_t>(std::clamp(accumulator, -stateLimit, stateLimit - 1)) & 0xffffffu);
        }
        // With admitted word inputs each accumulator adds at most six 2^47
        // terms per frame. Starting within 48 bits, 32 frames stay below 2^55;
        // signed56 wrap is unreachable in this API's block domain.
        Edge m_edge;
        State m_state;
    };
}
