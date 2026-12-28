#pragma once

#include <array>
#include <cstdint>

namespace fna
{
    // Isolated 32-frame coefficient transition. Inputs and outputs are signed
    // Q23 words; wide targets are integer Q23 units before signed-word limiting.
    // This does not design coefficients or process audio.
    class FilterTransitionCandidate
    {
    public:
        static constexpr int32_t wordMin = -8388608;
        static constexpr int32_t wordMax = 8388607;
        static constexpr int64_t wideLimit = int64_t(1) << 31;
        static constexpr unsigned framesPerBlock = 32;
        using Triplet = std::array<int32_t, 3>; // feedback2, feedback1, forward
        using WideTriplet = std::array<int64_t, 3>;
        struct Frame { Triplet coefficients{}; int32_t middle = 0; };

        explicit FilterTransitionCandidate(bool lowerEdge) : m_lower(lowerEdge) {}

        bool seed(uint16_t previousFrequency, Triplet stored = {})
        {
            if(previousFrequency > 2047 || m_active || !valid(stored)) return false;
            m_frequency = previousFrequency;
            m_stored = stored;
            m_ready = true;
            return true;
        }

        bool beginBlock(uint16_t frequency, WideTriplet wideTarget)
        {
            if(!m_ready || m_active || frequency > 2047 || !valid(wideTarget)) return false;
            for(unsigned i = 0; i < 3; ++i)
            {
                m_target[i] = limit(wideTarget[i]);
                // The original subtracts the saved word from the accumulator (wide target) for three of the six words, and from the
                // already limited target word for the other two: feedback1 of the upper edge and the forward word of the lower edge
                // (measured on random saved states, docs/DSP-MD.md (MD chain with a real machine source: review record (audit gap 2; gaps 6, 7, 9 in part))).
                const bool fromLimited = m_lower ? i == 2 : i == 1;
                m_delta[i] = limit((fromLimited ? int64_t(m_target[i]) : wideTarget[i]) - m_stored[i]);
            }
            m_middleDelta = m_lower ? limit(-2 * int64_t(m_delta[2])) : 0;
            m_falling = frequency < m_frequency;
            m_nextFrequency = frequency;
            m_frame = 0;
            m_active = true;
            return true;
        }

        bool next(Frame& out)
        {
            if(!m_active) return false;
            const int64_t n = m_frame;
            const int64_t weight = m_falling ? (n == 0 ? 0 : (n - 1) * (65 - n)) : n * n;
            Frame result;
            for(unsigned i = 0; i < 3; ++i)
                result.coefficients[i] = limit(floorDiv(m_stored[i] * 1024LL + m_delta[i] * weight, 1024));
            if(m_lower)
                result.middle = limit(floorDiv(-2LL * m_stored[2] * 1024 + m_middleDelta * weight, 1024));
            out = result;
            if(++m_frame == framesPerBlock)
            {
                m_stored = m_target; // The next old word is the target, not sample 31.
                m_frequency = m_nextFrequency;
                m_active = false;
            }
            return true;
        }

        // The 32 frames of the block just begun, the same values as 32 calls of next(). A block whose deltas are all zero (a control that did not
        // move: the usual case) has 32 equal frames, so it is computed once (M52).
        bool nextBlock(std::array<Frame, framesPerBlock>& out)
        {
            if(!m_active) return false;
            if(m_frame == 0 && m_delta[0] == 0 && m_delta[1] == 0 && m_delta[2] == 0 && m_middleDelta == 0)
            {
                Frame result;
                for(unsigned i = 0; i < 3; ++i) result.coefficients[i] = limit(floorDiv(m_stored[i] * 1024LL, 1024));
                if(m_lower) result.middle = limit(floorDiv(-2LL * m_stored[2] * 1024, 1024));
                out.fill(result);
                m_stored = m_target;
                m_frequency = m_nextFrequency;
                m_frame = framesPerBlock;
                m_active = false;
                return true;
            }
            for(unsigned n = 0; n < framesPerBlock; ++n) if(!next(out[n])) return false;
            return true;
        }

        // The block just begun when it has one frame throughout (no delta: the usual settled control): that frame, with the same state change as
        // nextBlock's fast path, and true; false (nothing changed) when the block moves, so the caller takes nextBlock. Lets the audio stage run on
        // one frame instead of a 32-frame table (fnaFilterPairCandidate.h, 2026-10-31).
        bool nextBlockConstant(Frame& out)
        {
            if(!m_active || m_frame != 0 || m_delta[0] != 0 || m_delta[1] != 0 || m_delta[2] != 0 || m_middleDelta != 0) return false;
            Frame result;
            for(unsigned i = 0; i < 3; ++i) result.coefficients[i] = limit(floorDiv(m_stored[i] * 1024LL, 1024));
            if(m_lower) result.middle = limit(floorDiv(-2LL * m_stored[2] * 1024, 1024));
            out = result;
            m_stored = m_target;
            m_frequency = m_nextFrequency;
            m_frame = framesPerBlock;
            m_active = false;
            return true;
        }

        // A block whose audio is skipped (a resting chain, Engine "Rest below hearing"): the same state change as beginBlock + the 32 frames, without the frames.
        // After it the next block glides from this block's target, as it does behind a block that ran (TASKS 17, 2026-11-01).
        bool skipBlock(uint16_t frequency, WideTriplet wideTarget)
        {
            if(!beginBlock(frequency, wideTarget)) return false;
            m_stored = m_target;
            m_frequency = m_nextFrequency;
            m_frame = framesPerBlock;
            m_active = false;
            return true;
        }

        Triplet stored() const { return m_stored; }
        uint16_t previousFrequency() const { return m_frequency; }
        bool active() const { return m_active; }

    private:
        static int64_t floorDiv(int64_t numerator, int64_t denominator)
        {
            const int64_t quotient = numerator / denominator;
            return quotient - (numerator < 0 && numerator % denominator != 0 ? 1 : 0);
        }
        static int32_t limit(int64_t value)
        {
            return value < wordMin ? wordMin : value > wordMax ? wordMax : static_cast<int32_t>(value);
        }
        static bool valid(Triplet values)
        {
            for(auto value : values) if(value < wordMin || value > wordMax) return false;
            return true;
        }
        static bool valid(WideTriplet values)
        {
            for(auto value : values) if(value < -wideLimit || value > wideLimit) return false;
            return true;
        }

        bool m_lower = false;
        bool m_ready = false;
        bool m_active = false;
        bool m_falling = false;
        uint8_t m_frame = 0;
        uint16_t m_frequency = 0;
        uint16_t m_nextFrequency = 0;
        Triplet m_stored{};
        Triplet m_target{};
        Triplet m_delta{};
        int32_t m_middleDelta = 0;
    };
}
