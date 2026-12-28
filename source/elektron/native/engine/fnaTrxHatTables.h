#pragma once

#include "fnaTableSourceKind.h"
#include "romTables/trxHatWindows.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The six square-wave windows of TRX-CH, TRX-OH and TRX-CY (docs/DSP-MD.md (TRX-CH (closed hi-hat) machine review)), concatenated: periods 114, 102, 86, 80, 58
    // and 52 words. Two sources:
    //
    //   Original  the 492 words read from the original (engine/romTables/trxHatWindows.h; owner decision 2026-10-16).
    //   Fna       generated: the first half of each window is +0x7ffcb9 and the rest -0x7ffcb9 (the first window's
    //             first 72 words are high, its remaining 42 low). This reproduces the original's 492 words exactly.
    class TrxHatFnaTables
    {
    public:
        static constexpr size_t windowCount = 6;
        static constexpr std::array<size_t, windowCount> period{114, 102, 86, 80, 58, 52};
        static constexpr std::array<size_t, windowCount> base{0, 114, 216, 302, 382, 440};
        static constexpr size_t totalLength = 492;
        struct View { const int32_t* windows = nullptr; };

        static View original() { return {romTables::trxHatWindows.data()}; }
        void generate()
        {
            for(size_t k = 0; k < windowCount; ++k)
            {
                const size_t high = k == 0 ? 72 : period[k] / 2;
                for(size_t i = 0; i < period[k]; ++i) m_windows[base[k] + i] = i < high ? 0x7ffcb9 : -0x7ffcb9;
            }
        }
        [[nodiscard]] View fna() const { return {m_windows.data()}; }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }

    private:
        std::array<int32_t, totalLength> m_windows{};
    };
}
