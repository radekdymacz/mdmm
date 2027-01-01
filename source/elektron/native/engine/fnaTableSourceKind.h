#pragma once

#include "fnaRomTablesGate.h"

#include <cstdint>

namespace fna
{
    // Which data the table-driven stages read (docs/ROM-TABLES.md). "Original" is the default of the "original" build
    // variant: lookup tables of the original machine, held in engine/romTables/ only, so the sound matches. "Fna" is the
    // product's own approximation (TrxBdFnaTransient, TrackEqKnobLaw, TrackDriveKnobLaw), kept as the
    // switchable alternative that replaces the tables before any release. A build with the tables is not
    // releasable (scripts/fna-provenance-check.sh).
    //
    // The "independent" build variant (FNA_ROM_TABLES=0, docs/HOSTING.md (Public beta (0.0.1-beta))) compiles no original data: Original is not
    // selectable there, every request for it is answered with Fna (effectiveTableSource), and Fna is the default.
    enum class TableSource : uint8_t { Original = 0, Fna = 1 };

    // A build with places for the tables (FNA_TABLE_SLOTS) is the independent variant until they are filled, before the first engine.
#if FNA_TABLE_SLOTS
    inline bool tableSlotsFilled = false;
    inline bool romTablesThere() { return tableSlotsFilled; }
#else
    constexpr bool romTablesThere() { return FNA_ROM_TABLES != 0; }
#endif
    inline FNA_TABLE TableSource defaultTableSource() { return romTablesThere() ? TableSource::Original : TableSource::Fna; }
    inline FNA_TABLE TableSource effectiveTableSource(const TableSource source) { return romTablesThere() ? source : TableSource::Fna; }

    // The FNA table set of a class that has generate()/fna(), built once on first use. For hosts and defaults that need
    // tables "without an engine at hand": the independent build variant has no original() data to fall back on.
    template<class T> const T& generatedTables()
    {
        static const T& tables = *[] { static T value; value.generate(); return &value; }();
        return tables;
    }

    inline constexpr const char* tableSourceName(const TableSource source)
    {
        return source == TableSource::Fna ? "fna" : "original";
    }
}
