#pragma once

#include "fnaRateConverter.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Stereo output converter from the fixed 44,100 Hz internal clock to a 44,100, 48,000, 88,200 or 96,000 Hz host: since R1 (2026-10-28) a thin
    // wrapper over RateConverter (fnaRateConverter.h), which holds the arithmetic this class had (same table rows, same ring, same dot order:
    // fnaHostResamplerTest and golden48 of fnaMixGoldenTest prove the bits). Original FNA engineering (windowed-sinc design), not recovered firmware.
    // See docs/HOSTING.md (Host output resampler) and docs/HOSTING.md (Host rate policy for the recovered path).
    //
    // * 44,100 Hz is an exact, zero-latency bit-for-bit pass-through.
    // * 48,000 / 88,200 / 96,000 Hz use an exact rational polyphase filter (147/160, 147/294, 147/320): the fractional phase is an integer remainder,
    //   never a floating accumulator. Kernel: 80-tap Kaiser-windowed sinc (cutoff = internal Nyquist), linear phase, group delay exactly `halfTaps`
    //   internal frames, DC gain exactly 1 per phase.
    // * Pull model: internalFramesFor(N) says how many internal frames to render, process() consumes exactly that many and writes exactly N host
    //   frames. The result is independent of how the host stream is split into blocks.
    // * prepare() allocates (the coefficient table); everything else is allocation- and lock-free and may run in an AudioWorklet or JUCE processBlock.
    class HostResampler
    {
    public:
        static constexpr uint32_t halfTaps = RateConverter::upHalfTaps;   // group delay, internal frames
        static constexpr uint32_t taps = RateConverter::upTaps;           // multiple of 8 (dot product lanes)
        static constexpr uint32_t basePhases = 320;                        // the 96 kHz grid of the kernelResponse() phase index; 48 kHz uses every 2nd
        static constexpr double kaiserBeta = RateConverter::kaiserBeta;

        // Rejects anything but 44100 / 48000 / 96000 (the hosts' rates; 88.2 kHz waits for R5, RateConverter itself takes it); a rejected call changes nothing.
        static constexpr bool hostRateAllowed(const uint32_t rate) { return rate == 44100 || rate == 48000 || rate == 96000; }
        bool prepare(const double hostRate)
        {
            if(!std::isfinite(hostRate) || hostRate < 1.0 || hostRate > 1.0e6 || hostRate != std::floor(hostRate) || !hostRateAllowed(uint32_t(hostRate))) return false;   // the cast of a NaN or a huge value is undefined
            return m_converter.prepare(RateConverter::internalRate, uint32_t(hostRate), 2);
        }
        // Back to frame zero with silent history (new epoch); keeps the rate.
        bool reset() { return m_converter.reset(); }

        bool prepared() const { return m_converter.prepared(); }
        uint32_t hostRate() const { return m_converter.outputRate(); }
        bool passThrough() const { return m_converter.passThrough(); }
        uint64_t hostFramesProduced() const { return m_converter.outputFramesProduced(); }
        uint64_t internalFramesConsumed() const { return m_converter.inputFramesConsumed(); }

        // Fixed converter group delay (all frequencies: the kernel is linear phase).
        uint32_t latencyInternalFrames() const { return m_converter.latencyInternalFrames(); }
        double latencyHostFrames() const { return double(latencyInternalFrames()) * hostRate() / RateConverter::internalRate; }
        // Ceiling in whole host frames of (internalPipelineFrames + converter delay), rounded once. Use for host latency reporting. 0 if unprepared/overflow.
        uint32_t totalLatencyHostFrames(const uint32_t internalPipelineFrames) const { return m_converter.totalLatencyOutputFrames(internalPipelineFrames); }

        // Exact number of internal frames process() must be given for the next `hostFrames` outputs (deterministic function of the stream position).
        uint32_t internalFramesFor(const uint32_t hostFrames) const { return m_converter.inputFramesFor(hostFrames); }
        // Upper bound of internalFramesFor(hostFrames) for any stream position.
        uint32_t maxInternalFramesFor(const uint32_t hostFrames) const { return m_converter.maxInputFramesFor(hostFrames); }

        // inFrames must equal internalFramesFor(hostFrames) exactly, else nothing happens and false is returned. Output buffers may not partially
        // overlap input buffers (identical pointers are fine in 44.1 kHz pass-through).
        bool process(const float* inLeft, const float* inRight, const uint32_t inFrames, float* outLeft, float* outRight, const uint32_t hostFrames)
        {
            if(!outLeft || !outRight) return false;
            const float* in[2] = {inLeft, inRight};
            float* out[2] = {outLeft, outRight};
            return m_converter.process(in, inFrames, out, hostFrames);
        }

        // Frequency response magnitude of the kernel at phase p (1..320, the 96 kHz grid: at 48 kHz only the even phases are rows, at 88.2 kHz the
        // grid is 294 and the index is the row itself) at a normalised frequency (cycles per internal frame). Measurement only.
        double kernelResponse(const uint32_t phase, const double cyclesPerFrame) const
        {
            const uint32_t den = m_converter.upPhases();
            if(den == 0 || phase < 1 || phase > basePhases) return 0.0;
            if(den == 294) return m_converter.kernelResponse(phase, cyclesPerFrame);
            const uint32_t scale = basePhases / den;
            return phase % scale ? 0.0 : m_converter.kernelResponse(phase / scale, cyclesPerFrame);
        }

        [[nodiscard]] const RateConverter& converter() const { return m_converter; }

    private:
        RateConverter m_converter;
    };
}
