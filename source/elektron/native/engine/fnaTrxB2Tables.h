#pragma once

#include "fnaTableSource.h"
#include "fnaTrxB2Candidate.h"
#include "romTables/trxB2HoldTable.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of TRX-B2: the 256-entry HOLD law (docs/DSP-MD.md (TRX-B2 (analogue-model second bass drum) machine review), "Tables and provenance"), from two sources:
    //
    //   Original  the 256 words of the original table, compiled in from engine/romTables/trxB2HoldTable.h (owner decision
    //             2026-10-16: match the original sound now, replace later; not releasable).
    //   Fna       FNA's own law, generated here without any original data: a rising Gompertz curve
    //             value(i) = round(2^23 * exp(-exp(-2.767793 - 3.131114 * (i - 800) / 100))), i = 712 + k (the position of the
    //             entry in the shared decay-table region), clamped to $7fffff. Against the original: every entry within one
    //             LSB, 157 of 256 off by exactly one LSB (error 1.7e-7 of full scale).
    //
    // The rest of the machine (sine table, PT/DT/T3 laws) needs no table data. generate() allocates nothing.
    class TrxB2FnaTables
    {
    public:
        struct View { const int32_t* hold = nullptr; };

        static View original() { return {romTables::trxB2HoldTable.data()}; }
        void generate()
        {
            for(size_t k = 0; k < TrxB2Candidate::holdTableLength; ++k)
            {
                const double i = 712.0 + double(k);
                const long v = std::lround(8388608.0 * std::exp(-std::exp(-2.767793 - 3.131114 * (i - 800.0) / 100.0)));
                m_hold[k] = int32_t(v > 0x7fffff ? 0x7fffff : v);
            }
        }
        [[nodiscard]] View fna() const { return {m_hold.data()}; }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // The HOLD law a host uses when it converts knobs without an engine at hand (the original table, the default source).
        static const int32_t* defaultHoldTable() { if constexpr(romTablesCompiled) return original().hold; else return generatedTables<TrxB2FnaTables>().fna().hold; }

    private:
        std::array<int32_t, TrxB2Candidate::holdTableLength> m_hold{};
    };

    // FNA's default TRX-B2 controls: the default knobs through the default HOLD law.
    inline TrxB2Candidate::Raw defaultTrxB2Controls()
    {
        TrxB2Candidate::Raw raw;
        TrxB2Candidate::fromKnobs(TrxB2Candidate::defaultKnobs(), raw, TrxB2FnaTables::defaultHoldTable());
        return raw;
    }
}
