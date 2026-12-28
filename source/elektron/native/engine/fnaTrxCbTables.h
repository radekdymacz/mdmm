#pragma once

#include "fnaTableSourceKind.h"
#include "fnaTrxCbCandidate.h"
#include "fnaTrxPitchTables.h"
#include "romTables/trxCbDecay.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data TRX-CB reads besides the sine and the pitch-indexed resonator tables (docs/DSP-MD.md (TRX-CB (cowbell) machine review), "Tables and provenance"): the decay law
    // DT[612 .. 911] of the CPU control writer (the DEC and BUMP parameters), from two sources:
    //
    //   Original  the 300 words of the original CPU table, compiled in from engine/romTables/trxCbDecay.h (owner decision 2026-10-16; not
    //             releasable).
    //   Fna       FNA's own law, generated here without any original data: a rising Gompertz curve
    //             value(i) = round(2^23 * exp(-exp(-2.7677944 - 3.1311158 * (i - 800) / 100))), i = 612 + k, clamped to $7fffff
    //             (the same law as the TRX-B2 HOLD curve). Against the original: at most two LSB off (counts pinned by the unit test).
    //
    // generate() allocates nothing.
    class TrxCbFnaTables
    {
    public:
        struct View { const int32_t* decay = nullptr; };

        static View original() { return {romTables::trxCbDecay.data()}; }
        void generate()
        {
            for(size_t k = 0; k < TrxCbCandidate::decayTableLength; ++k)
            {
                const double i = double(TrxCbCandidate::decayTableFirst + k);
                const long v = std::lround(8388608.0 * std::exp(-std::exp(-2.7677944 - 3.1311158 * (i - 800.0) / 100.0)));
                m_decay[k] = int32_t(v > 0x7fffff ? 0x7fffff : v);
            }
        }
        [[nodiscard]] View fna() const { return {m_decay.data()}; }
        [[nodiscard]] View view(TableSource source) const { return source == TableSource::Original ? original() : fna(); }
        // The decay law a host uses when it converts knobs without an engine at hand (the original table, the default source).
        static const int32_t* defaultDecayTable() { if constexpr(romTablesCompiled) return original().decay; else return generatedTables<TrxCbFnaTables>().fna().decay; }

    private:
        std::array<int32_t, TrxCbCandidate::decayTableLength> m_decay{};
    };

    // FNA's default TRX-CB controls: the default knobs through the default decay law.
    inline TrxCbCandidate::Raw defaultTrxCbControls()
    {
        TrxCbCandidate::Raw raw;
        TrxCbCandidate::fromKnobs(TrxCbCandidate::defaultKnobs(), raw, TrxCbFnaTables::defaultDecayTable());
        return raw;
    }
}
