#pragma once

#include <cstdint>
#include <limits>

namespace fna
{
    // Isolated host/internal timeline conversion. This does not resample audio or
    // calculate a resampler's source demand. See docs/HOSTING.md (Host rate policy for the recovered path).
    class HostFrameClock
    {
    public:
        static constexpr uint32_t internalRate = 44100;
        static constexpr uint32_t controlBlockFrames = 32;
        struct Position
        {
            uint64_t hostFrame = 0;
            uint64_t internalFrame = 0; // floor(hostFrame * 44100 / hostRate)
            uint32_t remainder = 0;     // fractional internal frame: remainder / hostRate
            uint32_t hostRate = 0;
        };

        // Explicit bounded rate set. Failed preparation preserves the old epoch.
        bool prepare(double hostRate)
        {
            if(hostRate != 44100.0 && hostRate != 48000.0 && hostRate != 96000.0) return false;
            m_position = {0, 0, 0, uint32_t(hostRate)};
            return true;
        }
        bool reset()
        {
            if(!m_position.hostRate) return false;
            m_position = {0, 0, 0, m_position.hostRate};
            return true;
        }
        Position position() const { return m_position; }

        // Advance an exact elapsed-time position. The returned delta is the number
        // of whole internal frames crossed, NOT permission to render future input.
        // Zero-length calls are no-ops; overflow/unprepared failures are atomic.
        bool advance(uint64_t hostFrames, uint64_t& wholeInternalFrames)
        {
            if(!m_position.hostRate || hostFrames > maximum - m_position.hostFrame) return false;
            const uint64_t nextHost = m_position.hostFrame + hostFrames;
            uint64_t nextInternal = 0;
            uint32_t nextRemainder = 0;
            if(!scaleFloor(nextHost, internalRate, m_position.hostRate, nextInternal, nextRemainder)) return false;
            wholeInternalFrames = nextInternal - m_position.internalFrame;
            m_position = {nextHost, nextInternal, nextRemainder, m_position.hostRate};
            return true;
        }

        // First internal frame at or after an absolute host event's timestamp.
        // Colliding events must retain caller order; this object owns no queue.
        bool hostEventToInternal(uint64_t hostFrame, uint64_t& internalFrame) const
        { return m_position.hostRate && scaleCeil(hostFrame, internalRate, m_position.hostRate, internalFrame); }

        // First 32-frame raw-plan boundary at or after the host timestamp.
        // The caller must still check that this input boundary has not rendered.
        bool hostControlToInternal(uint64_t hostFrame, uint64_t& internalFrame) const
        {
            uint64_t frame = 0;
            if(!hostEventToInternal(hostFrame, frame)) return false;
            const uint64_t padding = (controlBlockFrames - frame % controlBlockFrames) % controlBlockFrames;
            if(frame > maximum - padding) return false;
            internalFrame = frame + padding;
            return true;
        }

        // First host frame at or after an internal timestamp (also useful for
        // ceiling a known internal-frame duration). Resampler latency is separate.
        bool internalToHostCeil(uint64_t internalFrame, uint64_t& hostFrame) const
        { return m_position.hostRate && scaleCeil(internalFrame, m_position.hostRate, internalRate, hostFrame); }

    private:
        static constexpr uint64_t maximum = std::numeric_limits<uint64_t>::max();
        // Divide before multiplying, keeping every intermediate in uint64_t on
        // native and WASM without __int128 or floating-point clock accumulation.
        static bool scaleFloor(uint64_t frames, uint32_t multiplier, uint32_t divisor,
                               uint64_t& whole, uint32_t& remainder)
        {
            const uint64_t quotient = frames / divisor;
            if(quotient > maximum / multiplier) return false;
            const uint64_t base = quotient * multiplier;
            const uint64_t fractional = (frames % divisor) * multiplier;
            const uint64_t extra = fractional / divisor;
            if(extra > maximum - base) return false;
            whole = base + extra;
            remainder = uint32_t(fractional % divisor);
            return true;
        }
        static bool scaleCeil(uint64_t frames, uint32_t multiplier, uint32_t divisor, uint64_t& result)
        {
            uint64_t whole = 0;
            uint32_t remainder = 0;
            if(!scaleFloor(frames, multiplier, divisor, whole, remainder) ||
               (remainder && whole == maximum)) return false;
            result = whole + (remainder != 0);
            return true;
        }
        Position m_position{};
    };
}
