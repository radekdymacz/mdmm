#include "mdMachines.h"

#include "mdKit.h"
#include "mdNames.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <utility>

namespace elektronData
{
	namespace
	{
		struct Entry
		{
			uint8_t id;
			const char* name;
		};

		constexpr std::array<Entry, 62> g_standard{{
			{0, "GND-EMPTY"}, {1, "GND-SIN"}, {2, "GND-NS"}, {3, "GND-IM"},
			{16, "TRX-BD"}, {17, "TRX-SD"}, {18, "TRX-XT"}, {19, "TRX-CP"}, {20, "TRX-RS"}, {21, "TRX-CB"},
			{22, "TRX-CH"}, {23, "TRX-OH"}, {24, "TRX-CY"}, {25, "TRX-MA"}, {26, "TRX-CL"}, {27, "TRX-XC"},
			{28, "TRX-B2"},
			{32, "EFM-BD"}, {33, "EFM-SD"}, {34, "EFM-XT"}, {35, "EFM-CP"}, {36, "EFM-RS"}, {37, "EFM-CB"},
			{38, "EFM-HH"}, {39, "EFM-CY"},
			{48, "E12-BD"}, {49, "E12-SD"}, {50, "E12-HT"}, {51, "E12-LT"}, {52, "E12-CP"}, {53, "E12-RS"},
			{54, "E12-CB"}, {55, "E12-CH"}, {56, "E12-OH"}, {57, "E12-RC"}, {58, "E12-CC"}, {59, "E12-BR"},
			{60, "E12-TA"}, {61, "E12-TR"}, {62, "E12-SH"}, {63, "E12-BC"},
			{64, "P-I-BD"}, {65, "P-I-SD"}, {66, "P-I-MT"}, {67, "P-I-ML"}, {68, "P-I-MA"}, {69, "P-I-RS"},
			{70, "P-I-RC"}, {71, "P-I-CC"}, {72, "P-I-HH"},
			{80, "INP-GA"}, {81, "INP-GB"}, {82, "INP-FA"}, {83, "INP-FB"}, {84, "INP-EA"}, {85, "INP-EB"},
			{112, "CTR-AL"}, {113, "CTR-8P"}, {120, "CTR-RE"}, {121, "CTR-GB"}, {122, "CTR-EQ"}, {123, "CTR-DX"},
		}};

		// X.14's own machines, and GND-SN-PRO with GND-SIN's id (its tables in the firmware, and its readme's names)
		constexpr std::array<Entry, 9> g_x14{{
			{1, "GND-SN-PRO"}, {4, "GND-SW"}, {5, "GND-PU"}, {7, "NFX-EV"}, {8, "NFX-CO"}, {9, "NFX-UC"},
			{29, "TRX-S2"}, {86, "INP-CA"}, {87, "INP-CB"},
		}};

		std::string numbered(const char* _prefix, const uint32_t _n)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "%s%02u", _prefix, _n);
			return text;
		}

		std::string uwName(const uint32_t _n)
		{
			if(_n < 32)
				return numbered("ROM-", _n + 1);
			if(_n >= 48 && _n < 64)
				return numbered("ROM-", _n - 48 + 33);
			switch(_n)
			{
			case 32: return "RAM-R1";
			case 33: return "RAM-R2";
			case 34: return "RAM-P1";
			case 35: return "RAM-P2";
			case 37: return "RAM-R3";
			case 38: return "RAM-R4";
			case 39: return "RAM-P3";
			case 40: return "RAM-P4";
			default: return {};
			}
		}
	}

	const char* mdOsName(const MdOs _os) { return _os == MdOs::X14 ? "OS X.14" : "OS 1.63"; }

	int mdLfoFieldMax(const size_t _field, const MdOs _os)
	{
		constexpr size_t shape1 = 2, shape2 = 3;
		return _os == MdOs::X14 && (_field == shape1 || _field == shape2) ? g_mdLfoShapeMaxX14 : g_mdLfoFieldMax[_field];
	}

	MdOs mdKitOs(const MdKit& _kit)
	{
		return _kit.isX14() ? MdOs::X14 : MdOs::Os163;
	}

	bool mdMachineHasTonal(const uint32_t _model)
	{
		// GND: SN SW PU; TRX: BD SD XT RS CB CL XC B2 S2; EFM: all (X.14's readme)
		switch(_model & ~g_mdTonalFlag)
		{
		case 1: case 4: case 5:
		case 16: case 17: case 18: case 20: case 21: case 26: case 27: case 28: case 29:
		case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39:
			return true;
		default:
			return false;
		}
	}

	std::string mdMachineName(uint32_t _model, const MdOs _os)
	{
		if(_os == MdOs::X14)
		{
			_model &= ~g_mdTonalFlag;
			for(const auto& e : g_x14)
				if(e.id == _model)
					return e.name;
		}
		if(_model & ~uint32_t{0xff})
			return {};
		if(_model & g_mdUwFlag)
			return uwName(_model & 0x7f);
		if(_model >= 96 && _model < 112)
			return numbered("MID-", _model - 96 + 1);
		for(const auto& e : g_standard)
			if(e.id == _model)
				return e.name;
		return {};
	}

	std::optional<uint32_t> mdMachineModel(const std::string& _name)
	{
		if(_name.empty())
			return {};
		for(uint32_t model = 0; model < 256; ++model)
			for(const auto os : {MdOs::Os163, MdOs::X14})
				if(mdMachineName(model, os) == _name)
					return model;
		return {};
	}

	namespace
	{
		struct SynthNames
		{
			const char* machine;
			std::array<const char*, 8> names;
		};

		// Synthesis pages: the names and their places as the machine's LCD shows them (OS 1.63, machineNamesFirmwareTest).
		// The manual's Appendix A has some in another order or spelling (P-I-SD, P-I-MA, EFM-SD, E12-BD, CTR-RE).
		const SynthNames g_synthNames[] = {
			{"TRX-BD", {"PTCH", "DEC", "RAMP", "RDEC", "STRT", "NOIS", "HARM", "CLIP"}},
			{"TRX-B2", {"PTCH", "DEC", "RAMP", "HOLD", "TICK", "NOIS", "DIRT", "DIST"}},
			{"TRX-S2", {"PTCH", "DEC", "NOIS", "NDEC", "POWR", "TUNE", "NTUN", "NTYP"}},
			{"TRX-SD", {"PTCH", "DEC", "BUMP", "BENV", "SNAP", "TONE", "TUNE", "CLIP"}},
			{"TRX-XT", {"PTCH", "DEC", "RAMP", "RDEC", "DAMP", "DIST", "DTYP", ""}},
			{"TRX-CP", {"CLPY", "TONE", "HARD", "RICH", "RATE", "ROOM", "RSIZ", "RTUN"}},
			{"TRX-RS", {"PTCH", "DEC", "DIST", "", "", "", "", ""}},
			{"TRX-CB", {"PTCH", "DEC", "ENH", "DAMP", "TONE", "BUMP", "", ""}},
			{"TRX-CH", {"GAP", "DEC", "HPF", "LPF", "MTAL", "", "", ""}},
			{"TRX-OH", {"GAP", "DEC", "HPF", "LPF", "MTAL", "", "", ""}},
			{"TRX-CY", {"RICH", "DEC", "TOP", "TTUN", "SIZE", "PEAK", "", ""}},
			{"TRX-MA", {"ATT", "SUS", "REV", "DAMP", "RATL", "RTYP", "TONE", "HARD"}},
			{"TRX-CL", {"PTCH", "DEC", "DUAL", "ENH", "TUNE", "CLIC", "", ""}},
			{"TRX-XC", {"PTCH", "DEC", "RAMP", "RDEC", "DAMP", "DIST", "DTYP", ""}},
			{"EFM-BD", {"PTCH", "DEC", "RAMP", "RDEC", "MOD", "MFRQ", "MDEC", "MFB"}},
			{"EFM-SD", {"PTCH", "DEC", "NOIS", "NDEC", "MOD", "MFRQ", "MDEC", "HPF"}},
			{"EFM-XT", {"PTCH", "DEC", "RAMP", "RDEC", "MOD", "MFRQ", "MDEC", "CLIC"}},
			{"EFM-CP", {"PTCH", "DEC", "CLPS", "CDEC", "MOD", "MFRQ", "MDEC", "HPF"}},
			{"EFM-RS", {"PTCH", "DEC", "MOD", "HPF", "SNAR", "SPTC", "SDEC", "SMOD"}},
			{"EFM-CB", {"PTCH", "DEC", "SNAP", "FB", "MOD", "MFRQ", "MDEC", ""}},
			{"EFM-HH", {"PTCH", "DEC", "TREM", "TFRQ", "MOD", "MFRQ", "MDEC", "FB"}},
			{"EFM-CY", {"PTCH", "DEC", "FB", "HPF", "MOD", "MFRQ", "MDEC", ""}},
			{"E12-BD", {"PTCH", "DEC", "SNAP", "SPLN", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-SD", {"PTCH", "DEC", "HP", "RING", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-HT", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-LT", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-CP", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-RS", {"PTCH", "DEC", "HP", "RATL", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-CB", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-CH", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-OH", {"PTCH", "DEC", "HP", "STOP", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-RC", {"PTCH", "DEC", "HP", "BELL", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-CC", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-BR", {"PTCH", "DEC", "HP", "REAL", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-TA", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-TR", {"PTCH", "DEC", "HP", "HPQ", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-SH", {"PTCH", "DEC", "HP", "SLEW", "STRT", "RTRG", "RTIM", "BEND"}},
			{"E12-BC", {"PTCH", "DEC", "HP", "BC", "STRT", "RTRG", "RTIM", "BEND"}},
			{"P-I-BD", {"PTCH", "DEC", "HARD", "HAMR", "TENS", "DAMP", "", ""}},
			{"P-I-SD", {"PTCH", "DEC", "HARD", "RING", "TENS", "RVOL", "RDEC", ""}},
			{"P-I-MT", {"PTCH", "DEC", "HARD", "HAMR", "TUNE", "DAMP", "SIZE", "POS"}},
			{"P-I-RS", {"PTCH", "DEC", "HARD", "RING", "RVOL", "RDEC", "", ""}},
			{"P-I-ML", {"PTCH", "DEC", "HARD", "TENS", "", "", "", ""}},
			{"P-I-MA", {"GRNS", "DEC", "GLEN", "", "SIZE", "HARD", "", ""}},
			{"P-I-HH", {"PTCH", "DEC", "CLSN", "RING", "AG", "AU", "BR", "CLOS"}},
			{"P-I-RC", {"PTCH", "DEC", "HARD", "RING", "AG", "AU", "BR", "GRAB"}},
			{"P-I-CC", {"PTCH", "DEC", "HARD", "RING", "AG", "AU", "BR", "GRAB"}},
			{"GND-EMPTY", {"", "", "", "", "", "", "", ""}},
			{"GND-SIN", {"PTCH", "DEC", "RAMP", "RDEC", "", "", "", ""}},
			{"GND-SN-PRO", {"PTC1", "DEC", "RAMP", "RDEC", "PTC2", "PTC3", "PTC4", "UNIS"}},
			{"GND-SW", {"PTC1", "DEC", "RAMP", "RDEC", "PTC2", "PTC3", "SKEW", "UNIS"}},
			{"GND-PU", {"PTC1", "DEC", "RAMP", "RDEC", "PTC2", "PTC3", "WIDT", "UNIS"}},
			{"GND-NS", {"DEC", "", "", "", "", "", "", ""}},
			{"GND-IM", {"UP", "UVAL", "DOWN", "DVAL", "", "", "", ""}},
			{"INP-GA", {"VOL", "GATE", "ATCK", "HLD", "DEC", "", "", ""}},
			{"INP-GB", {"VOL", "GATE", "ATCK", "HLD", "DEC", "", "", ""}},
			{"INP-FA", {"ALEV", "GATE", "FATK", "FHLD", "FDEC", "FDPH", "FFRQ", "FQ"}},
			{"INP-FB", {"ALEV", "GATE", "FATK", "FHLD", "FDEC", "FDPH", "FFRQ", "FQ"}},
			{"INP-EA", {"ALEV", "AHLD", "ADEC", "FQ", "FDPH", "FHLD", "FDEC", "FFRQ"}},
			{"INP-EB", {"ALEV", "AHLD", "ADEC", "FQ", "FDPH", "FHLD", "FDEC", "FFRQ"}},
			{"INP-CA", {"ATK", "REL", "THRE", "RTIO", "KNEE", "SIDE", "MKUP", "IVOL"}},
			{"INP-CB", {"ATK", "REL", "THRE", "RTIO", "KNEE", "SIDE", "MKUP", "IVOL"}},
			{"NFX-EV", {"DEL", "ATK", "DEC", "SUS", "HOLD", "REL", "RING", "NBAL"}},
			{"NFX-CO", {"ATK", "REL", "THRE", "RTIO", "KNEE", "SIDE", "MKUP", "NBAL"}},
			{"NFX-UC", {"TIM1", "TIM2", "TD", "TI", "FF", "FB", "DMIX", "NBAL"}},
			{"CTR-AL", {"SYN1", "SYN2", "SYN3", "SYN4", "SYN5", "SYN6", "SYN7", "SYN8"}},
			{"CTR-8P", {"P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8"}},
			{"CTR-RE", {"TIME", "MOD", "MFRQ", "FB", "FLTF", "FLTW", "MONO", "LEV"}},
			{"CTR-GB", {"DVOL", "PRED", "DEC", "DAMP", "HP", "LP", "GATE", "LEV"}},
			{"CTR-EQ", {"LF", "LG", "HF", "HG", "PF", "PG", "PQ", "GAIN"}},
			{"CTR-DX", {"ATCK", "REL", "TRHD", "RTIO", "KNEE", "HP", "OUTG", "MIX"}},
		};

		constexpr std::array<const char*, 8> g_effects{"AMD", "AMF", "EQF", "EQG", "FLTF", "FLTW", "FLTQ", "SRR"};
		constexpr std::array<const char*, 8> g_routing{"DIST", "VOL", "PAN", "DEL", "REV", "LFOS", "LFOD", "LFOM"};
		constexpr std::array<const char*, 8> g_sample{"PTCH", "DEC", "HOLD", "BRR", "STRT", "END", "RTRG", "RTIM"};
		constexpr std::array<const char*, 8> g_ramRecord{"MLEV", "MBAL", "ILEV", "IBAL", "CUE1", "CUE2", "LEN", "RATE"};
		constexpr std::array<const char*, 8> g_midi{"NOTE", "N2", "N3", "LEN", "VEL", "PB", "MW", "AT"};
		constexpr std::array<const char*, 8> g_midiEffects{"CC1D", "CC1V", "CC2D", "CC2V", "CC3D", "CC3V", "CC4D", "CC4V"};
		// B-082: as the machine's LCD shows them (gapProbesFirmwareTest w12clip, W12_SNAP_MACHINE=MID-01)
		constexpr std::array<const char*, 8> g_midiRouting{"CC5D", "CC5V", "CC6D", "CC6V", "PCHG", "LFOS", "LFOD", "LFOM"};
		constexpr std::array<const char*, 8> g_lfoOnly{"", "", "", "", "", "LFOS", "LFOD", "LFOM"};
		constexpr std::array<const char*, 8> g_ctr8pEffects{"P1TR", "P1PA", "P2TR", "P2PA", "P3TR", "P3PA", "P4TR", "P4PA"};
		constexpr std::array<const char*, 8> g_ctr8pRouting{"P5TR", "P5PA", "P6TR", "P6PA", "P7TR", "P7PA", "P8TR", "P8PA"};
		constexpr std::array<const char*, 8> g_none{"", "", "", "", "", "", "", ""};

		void put(MdParamNames& _out, const size_t _page, const std::array<const char*, 8>& _names)
		{
			for(size_t i = 0; i < 8; ++i)
				_out[_page * 8 + i] = _names[i];
		}
	}

	uint32_t mdMachineClips(const uint32_t _model, const MdOs _os)
	{
		const auto name = mdMachineName(_model, _os);
		if(name.empty() || name == "CTR-8P")
			return 0;
		// the EFFECTS page: AMD-AMF, EQF-EQG, FLTF-FLTW-FLTQ; ROUTING: LFOS-LFOD-LFOM
		constexpr uint32_t effects = (1u << 8) | (1u << 10) | (1u << 12) | (1u << 13);
		constexpr uint32_t lfo = (1u << 21) | (1u << 22);
		const auto family = mdMachineFamily(_model, _os);
		if(family == "MID")	// NOTE-N2-N3; CC1-4 D-V; CC5 D-V, CC6 D-V; the LFO
			return 0x03u | (0x55u << 8) | (0x05u << 16) | lfo;
		if(name == "CTR-RE" || name == "CTR-GB" || name == "CTR-EQ" || name == "CTR-DX")
			return lfo;
		static const std::pair<const char*, uint32_t> g_synthesis[] = {
			{"GND-SIN", 0x04}, {"TRX-BD", 0x04}, {"TRX-CY", 0x04}, {"GND-IM", 0x05},
			{"TRX-SD", 0x24}, {"TRX-XT", 0x24}, {"TRX-XC", 0x24}, {"E12-BD", 0x24}, {"E12-HT", 0x24}, {"E12-LT", 0x24},
			{"E12-CP", 0x24}, {"E12-CB", 0x24}, {"E12-CH", 0x24}, {"E12-CC", 0x24}, {"E12-TA", 0x24}, {"E12-TR", 0x24},
			{"TRX-CP", 0x60}, {"TRX-MA", 0x10}, {"P-I-MA", 0x10}, {"P-I-RS", 0x10},
			{"EFM-BD", 0x74}, {"EFM-SD", 0x34}, {"EFM-CP", 0x34}, {"EFM-HH", 0x34}, {"EFM-RS", 0x70},
			{"EFM-CB", 0x30}, {"EFM-CY", 0x30}, {"P-I-RC", 0x30}, {"P-I-CC", 0x30}, {"P-I-HH", 0x30},
			{"E12-SD", 0x20}, {"E12-RS", 0x20}, {"E12-OH", 0x20}, {"E12-RC", 0x20}, {"E12-BR", 0x20}, {"E12-SH", 0x20},
			{"E12-BC", 0x20}, {"P-I-SD", 0x20}, {"INP-GA", 0x06}, {"INP-GB", 0x06}, {"INP-EA", 0x32}, {"INP-EB", 0x32},
			// X.14, from its firmware's table of joined parameters
			{"GND-SN-PRO", 0x04}, {"GND-SW", 0x04}, {"GND-PU", 0x04}, {"NFX-EV", 0x3f}, {"NFX-CO", 0x5f},
			{"INP-CA", 0x5f}, {"INP-CB", 0x5f}};
		uint32_t synthesis = 0;
		for(const auto& [machine, bits] : g_synthesis)
			if(name == machine)
				synthesis = bits;
		return synthesis | effects | lfo;
	}

	std::string mdMachineFamily(const uint32_t _model, const MdOs _os)
	{
		const auto name = mdMachineName(_model, _os);
		if(name.empty())
			return {};
		if(name.rfind("P-I-", 0) == 0)
			return "P-I";
		return name.substr(0, 3);
	}

	bool mdMachineOffValue(const uint32_t _model, const size_t _param, const MdOs _os)
	{
		constexpr uint32_t values = (1u << 9) | (1u << 11) | (1u << 13) | (1u << 15) | (1u << 19);
		return _param < 24 && ((values >> _param) & 1u) && mdMachineFamily(_model, _os) == "MID";
	}

	MdMachineFacts mdMachineFacts(const uint32_t _model, const MdOs _os)
	{
		MdMachineFacts f;
		const auto name = mdMachineName(_model, _os);
		f.family = mdMachineFamily(_model, _os);
		f.sampler = f.family == "ROM" || name.rfind("RAM-P", 0) == 0;
		f.recorder = name.rfind("RAM-R", 0) == 0;
		f.audio = f.family != "MID" && f.family != "CTR";
		f.empty = name == "GND-EMPTY";
		return f;
	}

	MdParamNames mdMachineParamNames(const uint32_t _model, const MdOs _os)
	{
		MdParamNames out{};
		put(out, 0, g_none);
		put(out, 1, g_effects);
		put(out, 2, g_routing);
		const auto name = mdMachineName(_model, _os);
		const auto facts = mdMachineFacts(_model, _os);
		const auto& family = facts.family;
		if(name.empty())
			return out;
		if(facts.sampler)
			put(out, 0, g_sample);
		else if(facts.recorder)
			put(out, 0, g_ramRecord);
		else if(family == "MID")
		{
			put(out, 0, g_midi);
			put(out, 1, g_midiEffects);
			put(out, 2, g_midiRouting);
		}
		else
		{
			for(const auto& e : g_synthNames)
				if(name == e.machine)
					put(out, 0, e.names);
		}
		if(name == "CTR-8P")
		{
			put(out, 1, g_ctr8pEffects);
			put(out, 2, g_ctr8pRouting);
		}
		else if(name == "CTR-RE" || name == "CTR-GB" || name == "CTR-EQ" || name == "CTR-DX")
		{
			// B-082: their effects page is empty, their routing page holds the track's LFO knobs (the LCD)
			put(out, 1, g_none);
			put(out, 2, g_lfoOnly);
		}
		return out;
	}
}
