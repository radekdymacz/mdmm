#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace fna
{
    // Independently generated original-boot oscillator recurrence. No ROM data.
    // One prepared buffer is shared by an owner's voices/readers; copyable for
    // off-thread Engine preparation. See MD-WAVE-SOURCE-PRODUCER.md.
    class GeneratedMdWave
    {
    public:
        static constexpr uint32_t cycleIndices = 32768;
        void prepare()
        {
            std::vector<int32_t> wave(cycleIndices);
            constexpr double twoPi = 6.283185307179586476925286766559;
            constexpr double scale = 140737488355328.0;
            const int64_t coefficient = std::llround(scale * std::cos(twoPi / cycleIndices));
            int64_t previous = 0;
            int64_t current = static_cast<int64_t>(std::floor(scale * std::sin(twoPi / cycleIndices)));
            wave[0] = 0;
            wave[1] = highWord(current);
            for(uint32_t i = 2; i < cycleIndices; ++i)
            {
                const int64_t next = std::clamp<int64_t>(2 * multiply(coefficient, current) - previous,
                    -140737488355328LL, 140737488355327LL);
                wave[i] = highWord(next);
                previous = current;
                current = next;
            }
            m_wave = std::move(wave);
        }
        // The prepared 32768 words, or null before prepare(). Borrowed; valid until the next prepare/move-from.
        const int32_t* data() const { return m_wave.size() == cycleIndices ? m_wave.data() : nullptr; }
        bool wordAt(uint32_t index, int32_t& word) const
        {
            if(index >= cycleIndices || m_wave.size() != cycleIndices) return false;
            word = m_wave[index];
            return true;
        }
    private:
        static int64_t floorDivide(int64_t value, int64_t divisor)
        {
            return value / divisor - (value < 0 && value % divisor != 0 ? 1 : 0);
        }
        static int32_t highWord(int64_t value)
        {
            return static_cast<int32_t>(floorDivide(value, 16777216));
        }
        static int64_t multiply(int64_t a, int64_t b)
        {
            // Exact floor(a*b/2^47) without a 94-bit product. Split each signed
            // operand into signed high24 and unsigned low24. All partial products
            // and their sums fit int64; floor only after accumulating carries.
            const int64_t al = uint64_t(a) & 0xffffffULL;
            const int64_t bl = uint64_t(b) & 0xffffffULL;
            const int64_t ah = (a - al) / 16777216;
            const int64_t bh = (b - bl) / 16777216;
            const int64_t cross = ah * bl + al * bh + (al * bl) / 16777216;
            return 2 * ah * bh + floorDivide(cross, 8388608);
        }
        std::vector<int32_t> m_wave;
    };
}
