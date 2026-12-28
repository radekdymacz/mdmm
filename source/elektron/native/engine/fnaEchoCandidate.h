#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Independent floating candidate from original-instruction experiments documented
    // in MD-ECHO-AUDIO-REVIEW.md. Raw DSP-domain controls (Y:$150..$158 words); LiveReturnsMap converts the
    // front-panel knobs. Takes the whole address, write-speed and modulation range of the original
    // (docs/DSP-MD.md (Returns / master controls: exact range gate)): TIME up to 12 s at 20 BPM, MOD and MFRQ, any rate transition.
    class EchoCandidate
    {
    public:
        static constexpr size_t blockFrames = 32;
        static constexpr size_t ringSize = 97020;
        static constexpr double sampleRate = 44100.0;
        static constexpr double scale = 8388608.0;
        static constexpr uint32_t maximumWord = 0x7fffff;
        struct Controls
        {
            uint32_t gap = ringSize - 32 - 128;
            uint32_t step = 16384;
            uint32_t modulationDepth = 0;
            uint32_t modulationRate = 0;
            uint32_t feedback = 0;
            uint32_t highpass = 0;
            uint32_t lowpass = maximumWord;
            uint32_t crossfeed = 0;
            uint32_t level = 4194304;
        };

        bool prepare(double rate, const Controls& controls)
        {
            if(rate != sampleRate || !valid(controls)) return false;
            m_requested = m_active = controls;
            for(auto& ring : m_ring) ring.fill(0);
            m_guard.fill(0);
            m_high = {}; m_previous = {}; m_low = {};
            m_position = 0; m_gap = controls.gap; m_step = controls.step;
            m_stepDelta = 0; m_phase = 0; m_frame = 0; m_prepared = true;
            return true;
        }

        // Changes latch at the next original 32-frame boundary. No additional guessed smoothing: the
        // address planner below (second-order write-speed transition, read-distance correction, modulation)
        // reproduces the original for every control tuple the front panel can produce. A rate change
        // may overshoot below zero for a large drop; the write head then moves backwards through the
        // 64 words before the left ring (and the right ring's predecessor is the left ring's tail), as
        // in the original memory. Addresses outside that modelled memory read as zero and drop writes.
        bool setControls(const Controls& controls)
        {
            if(!valid(controls)) return false;
            m_requested = controls;
            return true;
        }

        // One stereo frame, allocation-free. Preparing all reads at block start and
        // deferring writes until block end preserves the original block dependency,
        // without adding latency or requiring host callbacks to be multiples of 32.
        bool process(float left, float right, float& outLeft, float& outRight)
        {
            if(!m_prepared || !validSample(left) || !validSample(right)) return false;
            if(m_frame == 0 && !beginBlock()) return false;
            const std::array<double, 2> input{double(left) * scale, double(right) * scale};
            std::array<double, 2> excitation{};
            for(size_t channel = 0; channel < 2; ++channel)
                excitation[channel] = quantize(2 * (input[channel] +
                    double(m_active.feedback) / scale * m_delayed[channel][m_frame]));
            const double cross = double(m_active.crossfeed) / scale;
            constexpr double total = double(0x7eb852) / scale;
            for(size_t channel = 0; channel < 2; ++channel)
            {
                const double mixed = quantize((total - cross) * excitation[channel] +
                                               cross * excitation[1 - channel]);
                const double high = m_high[channel] + mixed - m_previous[channel] -
                    double(m_active.highpass) / scale * quantize(m_high[channel]);
                m_previous[channel] = mixed;
                m_high[channel] = high;
                m_pending[channel][m_frame] = quantize(m_low[channel]);
                m_low[channel] += double(m_active.lowpass) / scale *
                    (quantize(high) - quantize(m_low[channel]));
            }
            outLeft = float(std::floor(saturate(m_delayed[0][m_frame] * m_active.level / scale)) / scale);
            outRight = float(std::floor(saturate(m_delayed[1][m_frame] * m_active.level / scale)) / scale);
            if(++m_frame == blockFrames)
            {
                for(size_t channel = 0; channel < 2; ++channel)
                    for(size_t frame = 0; frame < blockFrames; ++frame)
                        write(channel, m_write[frame], m_pending[channel][frame]);
                for(size_t channel = 0; channel < 2; ++channel)
                { m_high[channel] = quantize(m_high[channel]); m_low[channel] = quantize(m_low[channel]); }
                m_frame = 0;
            }
            return true;
        }

    private:
        // The raw DSP-domain control words of the original: distance 0..96988 words (the front panel reaches 1 or
        // more), write speed up to the 32768 read-speed cap, the 24-bit modulation phase. Which tuples the panel
        // produces is LiveReturnsMap::echoFromWords; every tuple is compared against the original instructions
        // (docs/DSP-MD.md (Returns / master controls: exact range gate)).
        static bool valid(const Controls& c)
        {
            return c.gap <= ringSize - 32 && c.step >= 1 && c.step <= 32768 &&
                c.modulationDepth <= 32768 && c.modulationRate <= 0xffffff &&
                c.feedback <= maximumWord && c.highpass <= maximumWord && c.lowpass <= maximumWord &&
                c.crossfeed <= maximumWord && c.level <= maximumWord;
        }
        static bool validSample(float value)
        {
            return std::isfinite(value) && value >= -1 && value <= float(maximumWord / scale);
        }
        static double saturate(double value)
        {
            return value < -scale ? -scale : value > maximumWord ? maximumWord : value;
        }
        static double quantize(double value) { return std::floor(saturate(value)); }
        bool beginBlock()
        {
            const auto controls = m_requested;
            const int64_t difference = int64_t(controls.step) - m_step;
            const int64_t step = m_step + (difference != 0 ? m_stepDelta : 0);
            const int64_t nextDelta = int64_t(std::floor(double(difference) / 2));
            std::array<int, blockFrames> writes{};
            std::array<int, blockFrames> reads{};
            double writePosition = m_position;
            for(size_t i = 0; i < blockFrames; ++i)
            {
                writePosition += double(step) / 16384;
                if(writePosition >= ringSize - 1) writePosition = 0;
                writes[i] = int(std::floor(writePosition));
            }
            const int64_t position = int64_t(std::floor(writePosition));
            const int64_t error = int64_t(controls.gap) - m_gap;
            double readStep = step + (error > 0 ? double(error) / 2 + 512 :
                                      error < 0 ? double(error) / 4 - 512 : 0);
            const uint32_t phase = (m_phase + controls.modulationRate) & 0xffffff;
            const int64_t signedPhase = phase >= 0x800000 ? int64_t(phase) - 0x1000000 : phase;
            readStep += double(controls.modulationDepth) *
                                           (std::abs(signedPhase) - 4194304) / scale;
            if(readStep >= 32768) readStep = 32768;
            if((m_gap <= 160 && readStep <= 16384) || (m_gap >= 0x17a5b && readStep >= 16384))
                readStep = step;
            // Original accumulator retains fractional gap/modulation correction.
            // Its later shift leaves 24 fractional address bits (10 in raw step).
            readStep = std::floor(readStep * 1024) / 1024;
            double readPosition = position + m_gap;
            if(readPosition >= ringSize - 1) readPosition -= ringSize;
            for(size_t i = 0; i < blockFrames; ++i)
            {
                readPosition += double(readStep) / 16384;
                if(readPosition >= ringSize - 1) readPosition = 0;
                reads[i] = int(std::floor(readPosition));
            }
            m_active = controls; m_position = position; m_step = step; m_stepDelta = nextDelta; m_phase = phase;
            m_gap += int64_t(std::floor(double(readStep) * blockFrames / 16384)) -
                     int64_t(std::floor(double(step) * blockFrames / 16384));
            m_write = writes;
            for(size_t channel = 0; channel < 2; ++channel)
                for(size_t frame = 0; frame < blockFrames; ++frame)
                    m_delayed[channel][frame] = read(channel, reads[frame]);
            return true;
        }

        // The original's memory around the rings. The reset clears 64 words before the left ring; a
        // right-ring address before its base is the end of the left ring (the rings are adjacent), so
        // wrapping each channel independently differs. Addresses outside that modelled memory read zero and
        // drop writes (the original would touch unrelated memory there; no panel setting reaches it).
        double read(const size_t channel, const int address) const
        {
            if(address >= 0 && address < int(ringSize)) return m_ring[channel][size_t(address)];
            if(address < 0 && address >= -int(guardWords))
                return channel == 0 ? m_guard[size_t(guardWords + address)] : m_ring[0][size_t(int(ringSize) + address)];
            return 0;
        }
        void write(const size_t channel, const int address, const double value)
        {
            if(address >= 0 && address < int(ringSize)) m_ring[channel][size_t(address)] = value;
            else if(address < 0 && address >= -int(guardWords))
            {
                if(channel == 0) m_guard[size_t(guardWords + address)] = value;
                else m_ring[0][size_t(int(ringSize) + address)] = value;
            }
        }

        std::array<std::array<double, ringSize>, 2> m_ring{};
        std::array<std::array<double, blockFrames>, 2> m_delayed{}, m_pending{};
        std::array<int, blockFrames> m_write{};
        static constexpr size_t guardWords = 64;
        std::array<double, guardWords> m_guard{};
        std::array<double, 2> m_high{}, m_previous{}, m_low{};
        Controls m_requested{}, m_active{};
        int64_t m_position = 0, m_gap = 0, m_step = 0, m_stepDelta = 0;
        uint32_t m_phase = 0;
        size_t m_frame = 0;
        bool m_prepared = false;
    };
}
