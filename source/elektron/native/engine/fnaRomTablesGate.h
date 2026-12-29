#pragma once
// FNA_ROM_TABLES selects what the table slots of romTables/ hold, the same in every file of a build:
//   0 (default)  nothing: the engine runs its own laws and its own sounds (TableSource::Fna).
//   1            the original machines' tables, from originalTables/ beside this folder (made by scripts/mdmm-original-tables.py, with its own
//                licence notice). The build sets it when that folder is there (MDMM_ORIGINAL_TABLES).
#ifndef FNA_ROM_TABLES
#define FNA_ROM_TABLES 0
#endif
