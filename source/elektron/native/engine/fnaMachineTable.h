#pragma once
// The one machine table (refactor 4, 2026-10-28; registry generation, docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) section 3): every voice machine the engine has, with
// its C ABI id (fna_set_track_machine, the web page's machine numbers, docs/MACHINES.md (Machine status map)), its code, its positional knob count (the lock slots and
// the knobs page) and keys, whether its silent state is down to nothing after a second (mayFreeze, the finding of the exact idle freeze of 2026-10-28; the
// rest below hearing of 2026-10-31 rests every Machinedrum one-shot and does not read it), and
// its node identity (family, kind, provenance, review record). The rows come from contract/schema/machines.json through scripts/fna-machines.mjs
// (engine/generated/fnaMachineRegistry.h; static_asserts tie every knob count and Monomachine id to the candidates' own constants), so a new
// machine is one enumerator, one JSON row and one adapter row (fnaMachineAdapters.cpp). Not a standalone header: fnaEngine.h includes it after
// the machine predicates (MachineType, the family helpers and the candidate constants it uses are declared there). fnaMachineTableTest proves the
// table equals the id chain, the knob-count rules and the freeze list it replaced.
#include "fnaNode.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna::machineTable
{
    struct Row
    {
        MachineType type;
        uint32_t abiId;        // the C ABI machine number (0 = none)
        const char* name;      // the machine's code as the engine and the page show it ("TRX-BD")
        uint8_t knobs;         // positional knobs (lock slots)
        bool mayFreeze;        // its silent state is down to nothing after a second (a review fact; the rest below hearing does not read it)
        const char* key;       // the stable registry key ("trx-bd", "mm-swave-saw")
        const char* web;       // the page's machine code ("GND-SN", "MM-SWAVE-SAW", "ROM-01")
        node::Family family;
        node::Kind kind;
        node::Provenance provenance;
        const char* const* knobKeys;   // the knob keys in lock-slot order (nullptr when the machine has no knob page)
        uint8_t knobKeyCount;
        const char* review;    // the review record under docs/
    };

    // C ABI id blocks (the web page's machine numbers): GND 2..5, TRX 6..11 and 22..28, EFM 12..19, P-I-MA 20, P-I-BD 21, sample player 29, RAM recorder 30,
    // later P-I 31..37, INP 38..43, TRX-S2 44, E12 45..60 (E12Kind order), MM 64..85 (MmMachineCandidate::abiId), control machines 86..107 (not voice machines:
    // fna_set_track_machine handles them), MULTI 108, WAVE 109, own voices 112..127 (reserved), MI-VA 128, external WebAssembly module 240 (reserved).
    inline constexpr uint32_t abiEfmFirst = 12, abiPiMa = 20, abiPiBd = 21, abiSampleFirst = 29, abiPiLaterFirst = 31, abiInpFirst = 38, abiTrxS2 = 44,
                              abiE12First = 45, abiControlFirst = 86, abiControlCount = 22, abiMulti = 108, abiWave = 109, abiMiVa = 128;

#include "generated/fnaMachineRegistry.h"

    // O(1) lookups: the row index by enumerator value (255 = none) and by ABI id.
    constexpr std::array<uint8_t, 256> buildByType()
    {
        std::array<uint8_t, 256> m{};
        for(auto& v : m) v = 255;
        for(size_t i = 0; i < rowCount; ++i) m[size_t(table[i].type)] = uint8_t(i);
        return m;
    }
    constexpr std::array<uint8_t, 256> buildByAbi()
    {
        std::array<uint8_t, 256> m{};
        for(auto& v : m) v = 255;
        for(size_t i = 0; i < rowCount; ++i) if(table[i].abiId < 256) m[table[i].abiId] = uint8_t(i);
        return m;
    }
    inline constexpr std::array<uint8_t, 256> byType = buildByType();
    inline constexpr std::array<uint8_t, 256> byAbi = buildByAbi();

    constexpr const Row* row(const MachineType type) { const auto i = byType[uint8_t(type)]; return i == 255 ? nullptr : &table[i]; }
    constexpr const Row* rowOfAbi(const uint32_t abi) { const auto i = abi < 256 ? byAbi[abi] : uint8_t(255); return i == 255 ? nullptr : &table[i]; }
    constexpr bool mayFreeze(const MachineType type) { const auto* r = row(type); return r && r->mayFreeze; }
    constexpr uint32_t knobCount(const MachineType type) { const auto* r = row(type); return r ? r->knobs : 4u; }
    constexpr const char* name(const MachineType type) { const auto* r = row(type); return r ? r->name : "?"; }
    constexpr uint32_t abiId(const MachineType type) { const auto* r = row(type); return r ? r->abiId : 0u; }
    constexpr const char* key(const MachineType type) { const auto* r = row(type); return r ? r->key : "?"; }

    // Every enumerator and every id is distinct, and the blocks of the comment above hold.
    constexpr bool distinct()
    {
        for(size_t i = 0; i < rowCount; ++i)
            for(size_t j = 0; j < i; ++j)
                if(table[i].type == table[j].type || table[i].abiId == table[j].abiId) return false;
        return true;
    }
    static_assert(distinct(), "machine rows: enumerators and ids are distinct");
}
