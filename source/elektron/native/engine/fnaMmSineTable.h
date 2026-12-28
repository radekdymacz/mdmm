#pragma once
// The Monomachine sine table: 8192 signed 24-bit words per cycle, generated at start-up by a second-order recurrence on
// 48-bit values (coefficient 0x7ffffd885869 / 2^47, seeds 0 and 0x1921:fb2aed). Reproduced exactly (0 word differences
// against the original table); no ROM data is stored.
#include "fnaMmDsp.h"
#include <array>
#include <cstdint>
#include <vector>

namespace fna::mm
{
    class SineTable
    {
    public:
        static constexpr uint32_t kSize = 8192;
        // Generates the table (off the audio thread). Idempotent.
        void prepare()
        {
            if(m_words.size() == kSize) return;
            m_words.assign(kSize, 0);
            constexpr int64_t cHi = 0x7ffffd, cLo = 0x885869;
            int64_t slotHi[2] = {0, 0x1921}, slotLo[2] = {0, 0xfb2aed};
            m_words[1] = 0x1921;
            int cur = 1;
            for(uint32_t n = 2; n < kSize; ++n)
            {
                const int64_t yHi = slotHi[cur], yLo = slotLo[cur];
                cur ^= 1; // the other slot holds the previous value and receives the new one
                int64_t a = (cLo * yLo) * 2;                               // unsigned x unsigned
                a = wrap56((a >> 24) + (cHi * yLo) * 2);                   // signed x unsigned
                a = wrap56(a + (yHi * cLo) * 2);                           // signed x unsigned
                a = wrap56((a >> 24) + (cHi * yHi) * 2);                   // signed x signed
                a = asl(a, 1);
                a = wrap56(a - (slotHi[cur] * 16777216 + slotLo[cur]));    // previous value
                const int64_t top = a >> 24;
                int64_t hi, lo;
                if(top > 0x7fffff) { hi = 0x7fffff; lo = 0xffffff; }       // long move saturates
                else if(top < -0x800000) { hi = -0x800000; lo = 0; }
                else { hi = top; lo = a & 0xffffff; }
                slotHi[cur] = hi; slotLo[cur] = lo;
                m_words[n] = int32_t(hi);
            }
            m_pairs.assign(2 * kSize, 0.0f);
            for(uint32_t i = 0; i < kSize; ++i)
            {
                const double v = double(m_words[i]) / 8388608.0, next = double(m_words[(i + 1) & (kSize - 1)]) / 8388608.0;
                m_pairs[2 * i] = float(v); m_pairs[2 * i + 1] = float(next - v);
            }
        }
        bool prepared() const { return m_words.size() == kSize; }
        // Table word at a cycle index (any integer; wraps modulo 8192).
        int32_t at(uint32_t _i) const { return m_words[_i & (kSize - 1)]; }
        // The 8192 words (null until prepared); the SWAVE and FM+ tables address the same data.
        const int32_t* data() const { return m_words.size() == kSize ? m_words.data() : nullptr; }
        // The float voices' interpolation pairs (value, next - value) as fractions (null until prepared; fnaMmGndFloat.h).
        const float* floatPairs() const { return m_pairs.size() == 2 * kSize ? m_pairs.data() : nullptr; }
    private:
        std::vector<int32_t> m_words;
        std::vector<float> m_pairs;
    };

    // The one generated sine every table-free reader shares (the pan angle of the track chain): built on first use, identical to the original
    // table word for word, so the pan needs no ROM data. MmSharedTables::prepare builds it before the audio callback runs.
    inline const SineTable& sharedSineTable()
    {
        static const SineTable table = [] { SineTable t; t.prepare(); return t; }();
        return table;
    }
}
