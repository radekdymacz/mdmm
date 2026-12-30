#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace elektronData
{
	// Machinedrum OS 1.63 machine ids as stored in a kit's model words.
	// Standard machines use the numbers of the manual's "SYSEX assign machine"
	// table (Appendix C). UW machines (ROM/RAM) set bit 7: the stored model is
	// 0x80 + the table's "c = 1" number. Verified on firmware: assigning ROM-05
	// with c = 1 stores 0x84.
	constexpr uint32_t g_mdUwFlag = 0x80;

	// The OS a machine id is for. X.14 (MDX) has every machine of OS 1.63, more machines of its own, and GND-SN-PRO
	// in GND-SIN's place: the same id and the same first four parameters. A kit's OS is mdKitOs.
	enum class MdOs : uint8_t { Os163, X14 };
	// Set in a machine's model in X.14's kits: the track's PTCH is in quarter tones (EDIT KIT's TONAL, else DEFAULT).
	// X.14 keeps it for every track, also where the machine has no such tuning.
	constexpr uint32_t g_mdTonalFlag = 0x20000;
	// The machines X.14 tunes with it
	bool mdMachineHasTonal(uint32_t _model);

	// The manual's name ("TRX-BD", "P-I-SD", "ROM-05"), or empty for an id the
	// table of _os does not define.
	std::string mdMachineName(uint32_t _model, MdOs _os = MdOs::Os163);
	std::optional<uint32_t> mdMachineModel(const std::string& _name);
	inline bool isKnownMdMachine(const uint32_t _model, const MdOs _os = MdOs::Os163) { return !mdMachineName(_model, _os).empty(); }
	struct MdKit;
	MdOs mdKitOs(const MdKit& _kit);
	const char* mdOsName(MdOs _os);		// "OS 1.63", "OS X.14"
	// The largest value of an LFO field (g_mdLfoFields)
	int mdLfoFieldMax(size_t _field, MdOs _os);

	// The 24 parameter names of a kit track holding this machine (manual
	// Appendix A): SYNTHESIS 0-7, EFFECTS 8-15, ROUTING 16-23. An empty name is
	// an unused slot. MID and CTR machines put their own controls on the effects
	// and routing pages; MID's ROUTING is CC5D CC5V CC6D CC6V PCHG LFOS LFOD LFOM and the
	// master-effect CTR machines' ROUTING holds only LFOS LFOD LFOM (B-082, read off the
	// machine's LCD); LFOS/LFOD/LFOM are at 21-23 on every machine.
	using MdParamNames = std::array<const char*, 24>;
	MdParamNames mdMachineParamNames(uint32_t _model, MdOs _os = MdOs::Os163);

	// MD-033: the "clips" the machine's LCD draws between two value boxes whose
	// parameters depend on each other (manual p.9). Bit i: parameters i and i + 1
	// (0-23: SYNTHESIS, EFFECTS, ROUTING, eight each) are joined. Measured on OS 1.63,
	// every machine and page (gapProbesFirmwareTest w12clip, which checks this table).
	// X.14's own machines: from the table its firmware draws them by.
	uint32_t mdMachineClips(uint32_t _model, MdOs _os = MdOs::Os163);

	// "TRX", "EFM", "E12", "P-I", "GND", "INP", "MID", "CTR", "ROM", "RAM", X.14's "NFX"; empty
	// for an unknown model.
	std::string mdMachineFamily(uint32_t _model, MdOs _os = MdOs::Os163);

	// What the editors ask of a machine, derived from its name in one place (DESIGN-REVIEW-2026-10-02.md
	// finding 16; the MD page's machineFacts in mdDeskModel.js is the same record): its family; whether it
	// plays a sample slot (ROM-nn, RAM-Pn: PTCH is its pitch) or records one (RAM-Rn: its synthesis page is
	// its recording setup); whether it makes sound of its own (not MID, not CTR); the empty track.
	struct MdMachineFacts
	{
		std::string family;	// mdMachineFamily; empty for an unknown model
		bool sampler = false;
		bool recorder = false;
		bool audio = true;
		bool empty = false;
	};
	// A MID machine's CC value can be off: the firmware puts 255 there itself when the CC number before it changes (CC1 to
	// CC4 and CC6; measured on OS 1.63). It stands in the machine's memory, a CC can't carry it.
	constexpr uint8_t g_mdOffValue = 0xff;
	bool mdMachineOffValue(uint32_t _model, size_t _param, MdOs _os = MdOs::Os163);
	MdMachineFacts mdMachineFacts(uint32_t _model, MdOs _os = MdOs::Os163);
}
