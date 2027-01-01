#pragma once
// FNA_ROM_TABLES selects what the table slots of romTables/ hold, the same in every file of a build:
//   0 (default)  nothing: the engine runs its own laws and its own sounds (TableSource::Fna).
//   1            the original machines' tables, from originalTables/ beside this folder (made by scripts/mdmm-original-tables.py, with its own
//                licence notice). The build sets it when that folder is there (MDMM_ORIGINAL_TABLES).
// FNA_TABLE_SLOTS: the slots are empty arrays a program may fill once, before its first engine (mdNative/nativeOriginalData.h). Until
// then it is a build without them.
#ifndef FNA_ROM_TABLES
#define FNA_ROM_TABLES 0
#endif
#ifndef FNA_TABLE_SLOTS
#define FNA_TABLE_SLOTS 0
#endif
#if FNA_TABLE_SLOTS && FNA_ROM_TABLES
#error "a build has the tables or places for them, not both"
#endif
#if FNA_TABLE_SLOTS
#define FNA_TABLE
#else
#define FNA_TABLE constexpr
#endif
