#pragma once

#include "fnaRateConverter.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Stereo input converter from a 44,100, 48,000, 88,200 or 96,000 Hz host to the fixed 44,100 Hz internal clock: the input-side mirror of
    // HostResampler (docs/HOSTING.md (Host audio input (INP machines and the RAM recorder)), docs/HOSTING.md (Host output resampler)). Since R1 (2026-10-28) a thin wrapper over RateConverter (fnaRateConverter.h),
    // which holds the arithmetic this class had (same rows, same eager production, same exact-zero shortcut: fnaHostInputResamplerTest and the INP
    // tests prove the bits). Original FNA engineering, not recovered firmware.
    //
    // * 44,100 Hz is an exact, zero-latency bit-for-bit pass-through.
    // * 48,000 / 88,200 / 96,000 Hz use an exact rational polyphase filter: internal frame m is the host signal evaluated at host time
    //   (m - delayInternalFrames) * R / 44100; the fractional phase is an integer remainder modulo 147, never a floating accumulator. Kernel:
    //   Kaiser-windowed sinc (beta 11) with its cutoff at the internal Nyquist, 88 taps at 48 kHz, 160 at 88.2 kHz, 176 at 96 kHz, linear phase,
    //   every phase normalised to unity DC gain.
    // * Push model with eager production: push() takes host frames in any partition, and every internal frame whose kernel is complete is produced
    //   at once into a FIFO. The produced stream depends only on the host stream, not on how it was split into callbacks. pull() takes internal
    //   frames, in any number, from the FIFO.
    // * The fixed delay is 44 internal frames (40 for the kernel's half width, 4 so that every internal frame the engine asks for was already
    //   produced when it is asked for, see docs/HOSTING.md (Host audio input (INP machines and the RAM recorder)) "Causality").
    // * prepare() allocates (the coefficient table); everything else is allocation- and lock-free.
    class HostInputResampler
    {
    public:
        static constexpr uint32_t delayInternalFrames = RateConverter::downDelayHostInput;
        static constexpr uint32_t phases = RateConverter::downPhases;    // denominator of the phase at 48, 88.2 and 96 kHz
        static constexpr double kaiserBeta = RateConverter::kaiserBeta;
        static constexpr uint32_t fifoCapacity = RateConverter::fifoCapacity;   // internal frames

        // Rejects anything but 44100 / 48000 / 96000 (the hosts' rates; 88.2 kHz waits for R5, RateConverter itself takes it); a rejected call changes nothing.
        static constexpr bool hostRateAllowed(const uint32_t rate) { return rate == 44100 || rate == 48000 || rate == 96000; }
        bool prepare(const double hostRate)
        {
            if(!std::isfinite(hostRate) || hostRate < 1.0 || hostRate > 1.0e6 || hostRate != std::floor(hostRate) || !hostRateAllowed(uint32_t(hostRate))) return false;   // the cast of a NaN or a huge value is undefined
            return m_converter.prepare(uint32_t(hostRate), RateConverter::internalRate, 2, delayInternalFrames);
        }
        // Back to frame zero with silent history (new epoch); keeps the rate.
        bool reset() { return m_converter.reset(); }

        [[nodiscard]] bool prepared() const { return m_converter.prepared(); }
        [[nodiscard]] uint32_t hostRate() const { return m_converter.inputRate(); }
        [[nodiscard]] bool passThrough() const { return m_converter.passThrough(); }
        [[nodiscard]] uint64_t hostFramesPushed() const { return m_converter.inputFramesConsumed(); }
        [[nodiscard]] uint64_t internalFramesProduced() const { return m_converter.outputFramesProduced(); }
        [[nodiscard]] uint32_t available() const { return m_converter.available(); }

        // Fixed group delay of the converter in internal frames (all frequencies: linear phase), 0 at 44.1 kHz.
        [[nodiscard]] uint32_t latencyInternalFrames() const { return m_converter.latencyInternalFrames(); }
        [[nodiscard]] double latencyHostFrames() const { return double(latencyInternalFrames()) * hostRate() / RateConverter::internalRate; }
        // Upper bound of the internal frames that `hostFrames` pushed frames produce.
        [[nodiscard]] uint32_t maxInternalFramesFor(const uint32_t hostFrames) const { return prepared() ? hostFrames : 0; }

        // Takes `hostFrames` host frames (null channels are silence, a null right channel repeats the left one). Returns false and changes nothing
        // when unprepared or when the FIFO could not hold the result.
        bool push(const float* const left, const float* const right, const uint32_t hostFrames)
        {
            const float* in[2] = {left, right ? right : left};
            return m_converter.push(left ? in : nullptr, hostFrames);
        }
        // Moves `frames` internal frames out of the FIFO (frames <= available(), else false and nothing happens).
        bool pull(float* const left, float* const right, const uint32_t frames)
        {
            if(frames && (!left || !right)) return false;
            float* out[2] = {left, right};
            return m_converter.pull(out, frames);
        }

        // Frequency response magnitude of the kernel at phase `rest` (0..146) at a normalised frequency (cycles per host frame). Measurement only.
        [[nodiscard]] double kernelResponse(const uint32_t rest, const double cyclesPerHostFrame) const { return m_converter.kernelResponse(rest, cyclesPerHostFrame); }

        [[nodiscard]] const RateConverter& converter() const { return m_converter; }

    private:
        RateConverter m_converter;
    };
}
