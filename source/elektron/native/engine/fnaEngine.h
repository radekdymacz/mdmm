#pragma once

#include "fnaMdTrackBlockCandidate.h"
#include "fnaChainWord.h"
#include "fnaTrackListen.h"
#include "fnaTrackEqControlCandidate.h"
#include "fnaTrackEqKnobLaw.h"
#include "fnaTrackEqOffsetLaw.h"
#include "fnaTrackDriveKnobLaw.h"
#include "fnaTableSource.h"
#include "fnaMixerCandidate.h"
#include "fnaMixGraph.h"
#include "fnaCost.h"
#include "fnaMixStrip.h"
#include "fnaGeneratedMdWave.h"
#include "fnaGndRawSourceCandidate.h"
#include "fnaGndNsRawSourceCandidate.h"
#include "fnaGndImRawSourceCandidate.h"
#include "fnaTrxBdCandidate.h"
#include "fnaTrxSdTables.h"
#include "fnaTrxXtTables.h"
#include "fnaTrxRsTables.h"
#include "fnaTrxB2Tables.h"
#include "fnaEfmCandidate.h"
#include "fnaTrxHatCandidate.h"
#include "fnaTrxHatTables.h"
#include "fnaTrxPitchTables.h"
#include "fnaTrxCpCandidate.h"
#include "fnaTrxCbCandidate.h"
#include "fnaTrxCbTables.h"
#include "fnaPiMaTables.h"
#include "fnaTrxCyCandidate.h"
#include "fnaTrxMaCandidate.h"
#include "fnaTrxClCandidate.h"
#include "fnaMiVa.h"
#include "fnaMiPlaits.h"
#include "fnaMiMmVoice.h"
#include "fnaMiPlaitsSynth.h"
#include "fnaMiPhys.h"
#include "fnaFaustMachine.h"   // every Faust machine (the Faust block, engine/generated/fnaFaustTable.h)
#include "fnaCircuit.h"
#include "fnaPartials.h"
#include "fnaVa2.h"
#include "fnaChaosVoice.h"
#include "fnaMulti.h"
#include "fnaMdStream.h"
#include "fnaWave.h"
#include "fnaGranular.h"
#include "fnaMmMachine.h"
#include "fnaSourceNoise.h"
#include "fnaTrxS2Candidate.h"
#include "fnaE12BdCandidate.h"
#include "fnaE12PairCandidate.h"
#include "fnaE12SingleCandidate.h"
#include "fnaPiBdCandidate.h"
#include "fnaPiMtCandidate.h"
#include "fnaPiMlCandidate.h"
#include "fnaPiSdCandidate.h"
#include "fnaPiRcCandidate.h"
#include "fnaPiCcCandidate.h"
#include "fnaPiHhCandidate.h"
#include "fnaPiRsCandidate.h"
#include "fnaPiTables.h"
#include "fnaInpTables.h"
#include "fnaMdSampleSystem.h"
#include "fnaMdControlClock.h"
#include "fnaNodeMod.h"
#include "fnaExtraFx.h"
#include "fnaTrackMask.h"
#include "fnaHeapArray.h"

#include <new>
#include "fnaMmChain.h"
#include "fnaPerf.h"
#include "fnaMdMidi.h"
#include "fnaMdCtrl.h"

#include <array>
#include <atomic>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    // Track editions (docs/HOSTING.md (Track editions)). One group is 16 tracks (the Machinedrum-style group; the second
    // group of a 32-track edition is the Monomachine-style group). `trackCount` is the size of ONE group and the
    // track count of the original 16-track project; the number of tracks of a prepared engine is runtime
    // state (Engine::trackCount(), 8 / 16 / 32 / 64), bounded by maxTrackCount. All storage is sized for
    // maxTrackCount, so no render path allocates.
    constexpr size_t trackGroupSize = 16;
    constexpr size_t trackCount = trackGroupSize;
    // maxTrackCount (128) and validTrackCount live in fnaTrackMask.h with the TrackMask that replaced the 64-bit track masks (Radek, 2026-10-28: 128 everywhere except the phone).
    static_assert(MdSampleSystem::trackCount == maxTrackCount, "the sample recorders are sized for the engine maximum");

    class Session;   // the knob hook of a machine row (Engine::MachineHooks::setKnobs) calls the Session's typed setter

    // The MdGnd* machines are the GND family (ids 0..3 in the original: EMPTY, SIN, NS, IM).
    // Every machine shares the recovered track chain, mixer and live block route. NS, IM and EMPTY
    // are always raw sources at 44100 Hz (docs/DSP-MD.md (GND-NS (noise) machine review), MD-GND-IM.md).
    enum class MachineType : uint8_t { MdGndSinCandidate, MdGndNsCandidate, MdGndImCandidate, MdGndEmptyCandidate,
                              MdTrxBdCandidate,   // TRX-BD (original id 16), docs/DSP-MD.md (TRX-BD (analogue-model bass drum) machine review)
                              MdTrxSdCandidate,   // TRX-SD (original id 17), docs/DSP-MD.md (TRX-SD (analogue-model snare drum) machine review)
                              MdTrxXtCandidate,   // TRX-XT (original id 18), docs/DSP-MD.md (TRX-XT (analogue-model tom / kick) machine review)
                              MdTrxXcCandidate,   // TRX-XC (original id 27), docs/DSP-MD.md (TRX-XC (analogue-model conga) machine review)
                              MdTrxRsCandidate,   // TRX-RS (original id 20), docs/DSP-MD.md (TRX-RS (analogue-model rim shot) machine review)
                              MdTrxB2Candidate,   // TRX-B2 (original id 28), docs/DSP-MD.md (TRX-B2 (analogue-model second bass drum) machine review)
                              // EFM block (original ids 32..39), docs/DSP-MD.md (EFM family (FM drum machines) review): keep contiguous, in EfmKind order.
                              MdEfmBdCandidate, MdEfmSdCandidate, MdEfmXtCandidate, MdEfmCpCandidate,
                              MdEfmRsCandidate, MdEfmCbCandidate, MdEfmHhCandidate, MdEfmCyCandidate,
                              // P-I block: keep contiguous (MA, then BD; isPiMachine's bounds follow). docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)
                              MdPiMaCandidate,    // P-I-MA (original id 68), docs/DSP-MD.md (P-I-MA (granular noise-grain resonator, maracas) machine review)
                              MdPiBdCandidate,    // P-I-BD (original id 64), docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)
                              MdTrxChCandidate,   // TRX-CH (original id 22), docs/DSP-MD.md (TRX-CH (closed hi-hat) machine review)
                              MdTrxOhCandidate,   // TRX-OH (original id 23), docs/DSP-MD.md (TRX-OH (open hi-hat) machine review)
                              MdTrxCpCandidate,   // TRX-CP (original id 19), docs/DSP-MD.md (TRX-CP (clap) machine review)
                              MdTrxCbCandidate,   // TRX-CB (original id 21), docs/DSP-MD.md (TRX-CB (cowbell) machine review)
                              MdTrxCyCandidate,   // TRX-CY (original id 24), docs/DSP-MD.md (TRX-CY (cymbal) machine review)
                              MdTrxMaCandidate,   // TRX-MA (original id 25), docs/DSP-MD.md (TRX-MA (maracas) machine review)
                              MdTrxClCandidate,   // TRX-CL (original id 26), docs/DSP-MD.md (TRX-CL (claves) machine review)
                              // The later P-I machines (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): contiguous, in C ABI id order (ids 31..)
                              MdPiMtCandidate,    // P-I-MT (original id 66), C ABI id 31
                              MdPiMlCandidate,    // P-I-ML (original id 67), C ABI id 32
                              MdPiSdCandidate,    // P-I-SD (original id 65), C ABI id 33
                              MdPiRcCandidate,    // P-I-RC (original id 70), C ABI id 34
                              MdPiCcCandidate,    // P-I-CC (original id 71), C ABI id 35
                              MdPiHhCandidate,    // P-I-HH (original id 72), C ABI id 36
                              MdPiRsCandidate,    // P-I-RS (original id 69), C ABI id 37

                              // INP block (original ids 80..85), docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review): keep contiguous, in InpCandidate::Variant order.
                              MdInpGaCandidate, MdInpGbCandidate, MdInpFaCandidate, MdInpFbCandidate,
                              MdInpEaCandidate, MdInpEbCandidate,
                              MdTrxS2Candidate,   // TRX-S2 (original id 29, unlinked in OS 1.63), docs/DSP-MD.md (TRX-S2 (second snare) machine review)
                              // E12 block (original ids 48..63), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review): keep contiguous, in E12Kind order; only implemented machines
                              // have an enumerator (e12Implemented lists their kinds in the same order; isE12Machine's upper bound is the last one).
                              MdE12BdCandidate,   // E12-BD (original id 48), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12HtCandidate,   // E12-HT (original id 50), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12LtCandidate,   // E12-LT (original id 51), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12CpCandidate,   // E12-CP (original id 52), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12CbCandidate,   // E12-CB (original id 54), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12ChCandidate,   // E12-CH (original id 55), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12OhCandidate,   // E12-OH (original id 56), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12CcCandidate,   // E12-CC (original id 58), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12TaCandidate,   // E12-TA (original id 60), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12TrCandidate,   // E12-TR (original id 61), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)
                              MdE12SdCandidate,   // E12-SD (original id 49), docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review): a pair machine (two samples, one mix)
                              MdE12RsCandidate,   // E12-RS (original id 53)
                              MdE12RcCandidate,   // E12-RC (original id 57)
                              MdE12BrCandidate,   // E12-BR (original id 59)
                              MdE12ShCandidate,   // E12-SH (original id 62)
                              MdE12BcCandidate,   // E12-BC (original id 63)
                              // the shared sample player (ROM-01..48 and RAM-P1..4 as a source slot) and the RAM recorder (RAM-R1..4 as a buffer),
                              // original ids 128..191 and 160..166, docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)
                              MdSamplePlayerCandidate, MdRamRecorderCandidate,
                              // Monomachine machines of the plug-in's MM tracks (docs/MACHINES.md (Monomachine machines on the MM tracks)): ABI id block 64..127, enum value = ABI id - 2.
                              // The voices and the chain behind them are exact against the original DSP (docs/MACHINES.md (Monomachine DSP audit (evidence audit, 2026-10-20))). 64 GND-GND, 65 GND-SIN, 66 GND-NOIS, 67 SID-6581, 68 SWAVE-SAW, 69 SWAVE-PULS, 70 SWAVE-ENS, 71 DPRO-WAVE, 72 DPRO-BBOX, 73 DPRO-DDRW, 74 DPRO-DENS, 75 FM+-STAT, 76 FM+-PAR, 77 FM+-DYN, 78 VO-6.
                              MdMmGndGndCandidate = 62, MdMmGndSinCandidate = 63, MdMmGndNoisCandidate = 64, MdMmSidCandidate = 65, MdMmSwaveSawCandidate = 66, MdMmSwavePulsCandidate = 67, MdMmSwaveEnsCandidate = 68,
                              MdMmDproWaveCandidate = 69, MdMmDproBboxCandidate = 70, MdMmDproDdrwCandidate = 71, MdMmDproDensCandidate = 72,
                              MdMmFmStatCandidate = 73, MdMmFmParCandidate = 74, MdMmFmDynCandidate = 75, MdMmVo6Candidate = 76,
                              // the FX machines (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): 79 FX-THRU, 80 FX-REVERB, 81 FX-CHORUS, 82 FX-DYNAMIX, 83 FX-RINGMOD, 84 FX-PHASER, 85 FX-FLANGER
                              MdMmFxThruCandidate = 77, MdMmFxReverbCandidate = 78, MdMmFxChorusCandidate = 79, MdMmFxDynamixCandidate = 80, MdMmFxRingmodCandidate = 81, MdMmFxPhaserCandidate = 82, MdMmFxFlangerCandidate = 83,
                              // 86 REC-PLAY (mdmm, fnaMmRec.h): our own machine on the Monomachine chain, it plays a recording
                              MdMmRecPlayCandidate = 84,
                              // Mutable Instruments-derived machines (MIT, third-party code in engine/third_party/mutable): ABI id block 128..191,
                              // enum value = ABI id - 2 (docs/ENGINE.md (Machines)). MI-VA is ABI id 128, docs/DSP-MD.md (MI-VA: the Plaits virtual analog engine as a machine).
                              MdMiVaCandidate = 126,
                              // The Plaits synth machines (docs/MACHINES.md Mutable Instruments machines 2.2, fnaMiPlaitsSynth.h): ABI ids 129..139, enum value = id - 2.
                              MdMiVcfCandidate = 127, MdMiPdCandidate = 128, MdMiTerrCandidate = 129, MdMiStrmCandidate = 130, MdMiChipCandidate = 131, MdMiShapCandidate = 132, MdMiFmCandidate = 133, MdMiFofCandidate = 134, MdMiAddCandidate = 135, MdMiChrdCandidate = 136, MdMiSwrmCandidate = 137,
                              // The Plaits noise, physical-modelling and drum machines (docs/MACHINES.md (Mutable Instruments machines, granular, effects and MIDI generators) 2.2): ABI ids 141..147
                              // (enum value = id - 2), one fixed order: NOIS PART STR MODL BD SD HH (fnaMiPlaits.h). They share one control record per kind (mdGndFamily.miPerc).
                              MdMiNoisCandidate = 139, MdMiPartCandidate = 140, MdMiStrCandidate = 141, MdMiModlCandidate = 142, MdMiBdCandidate = 143, MdMiSdCandidate = 144, MdMiHhCandidate = 145,
                              // The physical-model machines of the Mutable pack (ABI ids 150..155, enum value = id - 2; fnaMiPhys.h): RG-MODAL, RG-STRING, RG-SYMP, RG-FMV (Rings), EL-MODAL, EL-BOWED (Elements).
                              MdRgModalCandidate = 148, MdRgStringCandidate = 149, MdRgSympCandidate = 150, MdRgFmvCandidate = 151, MdElModalCandidate = 152, MdElBowedCandidate = 153,
                              // The own-voice block (ABI ids 112..127, enum value = id - 2; docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1))): 112 FM bell, the first Faust machine (engine/machines/fna-bell.dsp).
                              MdFnaBellCandidate = 110,
                              // 113 CIRCUIT: a small analog circuit solved at audio rate (engine/fnaCircuit.h, docs/machines/circuit.md).
                              MdCircuitCandidate = 111,
                              // 114 PARTIALS: an additive synthesiser, up to 256 partials, its filters as curves over the partial amplitudes (engine/fnaPartials.h, docs/machines/partials.md).
                              MdPartialsCandidate = 112,
                              // The Faust block 115..125 (enum value = id - 2; reserved 2026-11-08, contract/schema/machines.json faustSlots, docs/FAUST-HOWTO.md): a slot is a
                              // machine once its row is in machines.json (fnaFaustTable.h `built`). 115 FOLK THUMB/STOMP, 116 acoustic kick, 117 snare, 118 tom, 119 clap,
                              // 120 mallet, 121 hand drum, 122 chime, 123 pluck, 124 upright bass, 125 metal.
                              MdFnaStompCandidate = 113, MdFnaAkickCandidate = 114, MdFnaSnareCandidate = 115, MdFnaTomCandidate = 116, MdFnaClapCandidate = 117,
                              MdFnaMalletCandidate = 118, MdFnaHandCandidate = 119, MdFnaChimeCandidate = 120, MdFnaPluckCandidate = 121, MdFnaUbassCandidate = 122,
                              MdFnaMetalCandidate = 123,
                              // 126 FELT PIANO: a felt / prepared home upright (engine/machines/fna-piano.dsp; reserved 2026-11-08 after the block, faustSlots).
                              MdFnaPianoCandidate = 124,
                              // 127 CHAOS: a strange attractor integrated at audio rate, through the Monomachine chain (engine/fnaChaosVoice.h on the attractor core fnaAttractor.h, docs/machines/chaos.md); the last id of the own-voice block 112..127.
                              MdChaosCandidate = 125,
                              // The VA-2 block (ABI ids 192..223, enum value = id - 2; docs/MACHINES.md (VA-2: independent virtual-analog machine, plan (2026-10-30))): 192 VA, our own ladder-filter virtual analog (engine/fnaVa2.h).
                              MdVa2Candidate = 190,
                              // The instrument-pack machines (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 6): ABI id block 108..111, enum value = ABI id - 2. 108 MULTI.
                              MdMultiCandidate = 106, MdWaveCandidate = 107,
                              // The granular machines (ABI ids 160 GR-SMP and 161 GR-WAVE, enum value = id - 2; docs/MACHINES.md (Mutable Instruments machines, granular, effects and MIDI generators) section 3).
                              MdGrSmpCandidate = 158, MdGrWaveCandidate = 159 };

    constexpr bool isMiVaMachine(const MachineType machine) { return machine == MachineType::MdMiVaCandidate; }
    constexpr bool isMiPercMachine(const MachineType machine) { return machine >= MachineType::MdMiNoisCandidate && machine <= MachineType::MdMiHhCandidate; }
    constexpr size_t miPercKindOf(const MachineType machine) { return size_t(machine) - size_t(MachineType::MdMiNoisCandidate); }
    constexpr bool isVa2Machine(const MachineType machine) { return machine == MachineType::MdVa2Candidate; }
    constexpr bool isPartialsMachine(const MachineType machine) { return machine == MachineType::MdPartialsCandidate; }
    constexpr bool isChaosMachine(const MachineType machine) { return machine == MachineType::MdChaosCandidate; }
    constexpr bool isGranularMachine(const MachineType machine) { return machine == MachineType::MdGrSmpCandidate || machine == MachineType::MdGrWaveCandidate; }
    // The Mutable Instruments machines (MiMmVoice, fnaMiMmVoice.h): their sound runs through the Monomachine track chain, so the chain's page controls (AMP, FLT, EFX, LFOs) apply to them.
    constexpr bool isMiSynthMachine(const MachineType machine) { return machine >= MachineType::MdMiVcfCandidate && machine <= MachineType::MdMiSwrmCandidate; }   // the Plaits synth machines, enum values 127..137
    constexpr size_t miSynthSlot(const MachineType machine) { return size_t(machine) - size_t(MachineType::MdMiVcfCandidate); }
    constexpr bool isMiPhysMachine(const MachineType machine) { return machine >= MachineType::MdRgModalCandidate && machine <= MachineType::MdElBowedCandidate; }
    constexpr miphys::Kind miPhysKind(const MachineType machine) { return miphys::Kind(uint8_t(machine) - uint8_t(MachineType::MdRgModalCandidate)); }
    constexpr bool isMiMmSourceMachine(const MachineType machine) { return isMiVaMachine(machine) || isMiSynthMachine(machine) || isMiPhysMachine(machine) || isGranularMachine(machine) || isVa2Machine(machine) || isPartialsMachine(machine) || isChaosMachine(machine) || isMiPercMachine(machine); }
    // The Faust machines (engine/fnaFaustMachine.h): a built slot of the Faust block; its enumerator is its id - 2. The slot indexes mdGndFamily.faust.
    constexpr bool isFaustMachine(const MachineType machine) { return fausttable::builtId(size_t(machine) + 2); }
    constexpr size_t faustSlotOf(const MachineType machine) { return fausttable::slotOfId(size_t(machine) + 2); }
    constexpr bool isCircuitMachine(const MachineType machine) { return machine == MachineType::MdCircuitCandidate; }
    constexpr bool isMultiMachine(const MachineType machine) { return machine == MachineType::MdMultiCandidate || machine == MachineType::MdWaveCandidate || isGranularMachine(machine); }   // both read the track's instrument plan, and a note's key moves their pitch
    // The Monomachine machines (ABI ids 64..85) and their kind in MmMachineCandidate order.
    constexpr bool isMmMachine(const MachineType machine) { return machine >= MachineType::MdMmGndGndCandidate && machine <= MachineType::MdMmRecPlayCandidate; }   // enum values 62..84, ABI ids 64..86 (no gaps: every id 64..86 is a machine)
    constexpr bool hasMmChain(const MachineType machine) { return isMmMachine(machine) || isMiMmSourceMachine(machine); }   // the machines whose sound goes through the Monomachine track chain
    constexpr MmMachineCandidate::Kind mmKindOf(const MachineType machine)
    {
        switch(machine)
        {
        case MachineType::MdMmGndGndCandidate: return MmMachineCandidate::Kind::GndGnd;
        case MachineType::MdMmGndSinCandidate: return MmMachineCandidate::Kind::GndSin;
        case MachineType::MdMmGndNoisCandidate: return MmMachineCandidate::Kind::GndNois;
        case MachineType::MdMmSidCandidate: return MmMachineCandidate::Kind::Sid;
        case MachineType::MdMmSwaveSawCandidate: return MmMachineCandidate::Kind::SwaveSaw;
        case MachineType::MdMmSwavePulsCandidate: return MmMachineCandidate::Kind::SwavePuls;
        case MachineType::MdMmSwaveEnsCandidate: return MmMachineCandidate::Kind::SwaveEns;
        case MachineType::MdMmVo6Candidate: return MmMachineCandidate::Kind::Vo6;
        case MachineType::MdMmDproWaveCandidate: return MmMachineCandidate::Kind::DproWave;
        case MachineType::MdMmDproBboxCandidate: return MmMachineCandidate::Kind::DproBbox;
        case MachineType::MdMmDproDdrwCandidate: return MmMachineCandidate::Kind::DproDdrw;
        case MachineType::MdMmDproDensCandidate: return MmMachineCandidate::Kind::DproDens;
        case MachineType::MdMmFmStatCandidate: return MmMachineCandidate::Kind::FmStat;
        case MachineType::MdMmFmParCandidate: return MmMachineCandidate::Kind::FmPar;
        case MachineType::MdMmFxThruCandidate: return MmMachineCandidate::Kind::FxThru;
        case MachineType::MdMmFxReverbCandidate: return MmMachineCandidate::Kind::FxReverb;
        case MachineType::MdMmFxChorusCandidate: return MmMachineCandidate::Kind::FxChorus;
        case MachineType::MdMmFxDynamixCandidate: return MmMachineCandidate::Kind::FxDynamix;
        case MachineType::MdMmFxRingmodCandidate: return MmMachineCandidate::Kind::FxRingmod;
        case MachineType::MdMmFxPhaserCandidate: return MmMachineCandidate::Kind::FxPhaser;
        case MachineType::MdMmFxFlangerCandidate: return MmMachineCandidate::Kind::FxFlanger;
        case MachineType::MdMmRecPlayCandidate: return MmMachineCandidate::Kind::RecPlay;
        default: return MmMachineCandidate::Kind::FmDyn;
        }
    }
    constexpr MachineType mmMachineOf(const MmMachineCandidate::Kind kind)
    {
        constexpr MachineType machines[MmMachineCandidate::kindCount] = {MachineType::MdMmGndGndCandidate, MachineType::MdMmGndSinCandidate,
            MachineType::MdMmGndNoisCandidate, MachineType::MdMmSwaveSawCandidate, MachineType::MdMmFmStatCandidate, MachineType::MdMmFmParCandidate,
            MachineType::MdMmFmDynCandidate, MachineType::MdMmSidCandidate, MachineType::MdMmSwavePulsCandidate, MachineType::MdMmSwaveEnsCandidate, MachineType::MdMmVo6Candidate,
            MachineType::MdMmDproWaveCandidate, MachineType::MdMmDproBboxCandidate, MachineType::MdMmDproDdrwCandidate, MachineType::MdMmDproDensCandidate,
            MachineType::MdMmFxThruCandidate, MachineType::MdMmFxReverbCandidate, MachineType::MdMmFxChorusCandidate, MachineType::MdMmFxDynamixCandidate, MachineType::MdMmFxRingmodCandidate,
            MachineType::MdMmFxPhaserCandidate, MachineType::MdMmFxFlangerCandidate, MachineType::MdMmRecPlayCandidate};
        return machines[size_t(kind)];
    }
    constexpr bool isMdSampleMachine(const MachineType machine) { return machine == MachineType::MdSamplePlayerCandidate || machine == MachineType::MdRamRecorderCandidate; }

    constexpr bool isEfmMachine(const MachineType machine) { return machine >= MachineType::MdEfmBdCandidate && machine <= MachineType::MdEfmCyCandidate; }
    constexpr EfmKind efmKindOf(const MachineType machine) { return EfmKind(uint8_t(machine) - uint8_t(MachineType::MdEfmBdCandidate)); }

    // The E12 family: 12-bit factory samples on a shared playback core (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review)). The block of sixteen product machine ids (45..60, in E12Kind
    // order) is reserved; the enumerators exist for the implemented machines only, so the enumerator order is the order of `e12Implemented` and not the
    // E12Kind number: map with e12KindOf / e12MachineOfKind. A step that implements another machine appends its enumerator, its kind here (kinds in
    // E12Kind order among themselves), raises e12LastMachine, and gives a single-sample or pair machine its slot (e12SingleSlot, e12PairSlot). The list is in the
    // order the machines were implemented: every mapping goes through e12KindOf / e12MachineOfKind, so no enumerator value is renumbered when a machine is added.
    inline constexpr std::array<E12Kind, 16> e12Implemented{E12Kind::Bd, E12Kind::Ht, E12Kind::Lt, E12Kind::Cp, E12Kind::Cb, E12Kind::Ch, E12Kind::Oh,
        E12Kind::Cc, E12Kind::Ta, E12Kind::Tr, E12Kind::Sd, E12Kind::Rs, E12Kind::Rc, E12Kind::Br, E12Kind::Sh, E12Kind::Bc};
    constexpr MachineType e12LastMachine = MachineType::MdE12BcCandidate;
    constexpr bool isE12Machine(const MachineType machine) { return machine >= MachineType::MdE12BdCandidate && machine <= e12LastMachine; }
    constexpr E12Kind e12KindOf(const MachineType machine) { return e12Implemented[size_t(machine) - size_t(MachineType::MdE12BdCandidate)]; }
    constexpr size_t e12ImplementedCount = size_t(e12LastMachine) - size_t(MachineType::MdE12BdCandidate) + 1;
    // The machine of a kind, false when the kind is not implemented yet.
    constexpr bool e12MachineOfKind(const E12Kind kind, MachineType& out)
    {
        for(size_t i = 0; i < e12ImplementedCount; ++i)
            if(e12Implemented[i] == kind) { out = MachineType(size_t(MachineType::MdE12BdCandidate) + i); return true; }
        return false;
    }
    // The single-sample machines (HT LT CP, later CB CH OH CC TA TR) share one voice (E12SingleCandidate); E12-BD has its own.
    constexpr bool isE12SingleKind(const E12Kind kind) { return E12FnaTables::singleSampleIndex(kind) < E12FnaTables::sampleKinds; }
    constexpr bool isE12SingleMachine(const MachineType machine) { return isE12Machine(machine) && isE12SingleKind(e12KindOf(machine)); }
    inline constexpr size_t e12SingleSlotCount = 9;
    // The track's storage slot of a single-sample machine's controls: the nine single kinds in E12Kind order.
    inline constexpr std::array<E12Kind, e12SingleSlotCount> e12SingleKinds{E12Kind::Ht, E12Kind::Lt, E12Kind::Cp, E12Kind::Cb, E12Kind::Ch, E12Kind::Oh, E12Kind::Cc, E12Kind::Ta, E12Kind::Tr};
    constexpr size_t e12SingleSlot(const E12Kind kind)
    {
        for(size_t i = 0; i < e12SingleSlotCount; ++i) if(e12SingleKinds[i] == kind) return i;
        return e12SingleSlotCount;
    }
    // The pair machines (SD RS RC BR SH BC) share one voice (E12PairCandidate): two samples at one position and a mix.
    constexpr bool isE12PairKind(const E12Kind kind) { return E12PairCandidate::hasWriter(kind); }
    constexpr bool isE12PairMachine(const MachineType machine) { return isE12Machine(machine) && isE12PairKind(e12KindOf(machine)); }
    inline constexpr size_t e12PairSlotCount = 6;
    // The track's storage slot of a pair machine's controls: the pair kinds in E12Kind order.
    inline constexpr std::array<E12Kind, e12PairSlotCount> e12PairKinds{E12Kind::Sd, E12Kind::Rs, E12Kind::Rc, E12Kind::Br, E12Kind::Sh, E12Kind::Bc};
    constexpr size_t e12PairSlot(const E12Kind kind)
    {
        for(size_t i = 0; i < e12PairSlotCount; ++i) if(e12PairKinds[i] == kind) return i;
        return e12PairSlotCount;
    }
    // Defaults for the original tables (E12-RS's writer reads a table; the engine recomputes the pair controls from their knob words whenever the table
    // source changes).
    inline std::array<E12PairCandidate::Controls, e12PairSlotCount> defaultE12PairSlots()
    {
        const auto tables = E12FnaTables::defaultView();
        std::array<E12PairCandidate::Controls, e12PairSlotCount> a;
        for(size_t i = 0; i < a.size(); ++i) a[i] = defaultE12PairControls(e12PairKinds[i], tables);
        return a;
    }
    inline std::array<E12SingleCandidate::Controls, e12SingleSlotCount> defaultE12SingleSlots()
    {
        std::array<E12SingleCandidate::Controls, e12SingleSlotCount> a;
        for(size_t i = 0; i < a.size(); ++i) a[i] = defaultE12SingleControls(e12SingleKinds[i]);
        return a;
    }

    // The P-I family: the delay lines are part of the sound generator. A monophonic track uses one delay region per track
    // (pim::DelayRegion, shared by its P-I machines like the original); every pool voice of a polyphonic track owns a region of
    // its own, cleared at its note start (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine), "Voice pool").
    constexpr bool isPiMachine(const MachineType machine) { return (machine >= MachineType::MdPiMaCandidate && machine <= MachineType::MdPiBdCandidate) || (machine >= MachineType::MdPiMtCandidate && machine <= MachineType::MdPiRsCandidate); }
    // The P-I machines after BD (MT .. RS): one generic path in the engine (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)).
    constexpr bool isLaterPiMachine(const MachineType machine) { return machine >= MachineType::MdPiMtCandidate && machine <= MachineType::MdPiRsCandidate; }
    // The P-I machines that keep delay lines (MA and ML have none: they use no delay memory).
    constexpr bool usesPiDelay(const MachineType machine)
    {
        return machine == MachineType::MdPiBdCandidate ||
               machine == MachineType::MdPiMtCandidate ||
               machine == MachineType::MdPiSdCandidate ||
               machine == MachineType::MdPiRcCandidate ||
               machine == MachineType::MdPiCcCandidate ||
               machine == MachineType::MdPiHhCandidate ||
               machine == MachineType::MdPiRsCandidate;
    }

    // The external-input machines: they read the host audio input (one channel of it) instead of making a sound of their own,
    // run on every block whether or not a note was played, and are always monophonic (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review)).
    constexpr bool isInpMachine(const MachineType machine) { return machine >= MachineType::MdInpGaCandidate && machine <= MachineType::MdInpEbCandidate; }
    constexpr InpCandidate::Variant inpVariantOf(const MachineType machine)
    { return InpCandidate::Variant(uint8_t(machine) - uint8_t(MachineType::MdInpGaCandidate)); }
    constexpr InpCandidate::Kind inpKindOf(const MachineType machine) { return InpCandidate::kindOf(inpVariantOf(machine)); }

    // Every machine of the engine is a Machinedrum machine (the FNA kick and sample prototypes were deleted).
    constexpr bool isGndFamilyMachine(const MachineType) { return true; }
    // Machines that carry their own raw source state beyond GND-SIN: NS, IM, EMPTY.
    constexpr bool isGndPlainMachine(const MachineType machine) { return machine > MachineType::MdGndSinCandidate; }

    // A clean-room, floating-point candidate based on the recovered MD GND-SIN
    // voice topology. It deliberately uses a generated sine rather than a
    // firmware table and stays a candidate until the private oracle validates
    // its control conversion and numeric behaviour.
    struct MdGndSinCandidateParameters
    {
        float baseFrequencyHz = 110.0f;
        float pitchRampHz = 0.0f;
        float amplitudeDecaySeconds = 0.28f;
        float pitchRampDecaySeconds = 0.045f;
        // Opt-in source calibration; legacy v1 gain/onset stay unchanged by default.
        bool referenceSource = false;
        // Separate opt-in: prepared original-derived waveform/floor lookup at
        // 44100 Hz. Takes precedence over referenceSource when both are true.
        // Physical phase/envelope policy remains a measured candidate.
        bool generatedWaveSource = false;
        // Explicit raw-control research mode, highest precedence. No float tau
        // conversion or physical-control smoothing; see MD-GND-RAW-INTEGRATION.md.
        bool rawSource = false;
        GndControlCandidate::Raw rawControls{};
        // The 0..127 knobs behind rawControls when they were set from knobs (setGndRawKnobs, raw locks);
        // the live LFO needs them to modulate one word and keep the others nominal.
        bool rawKnobsValid = false;
        std::array<uint8_t, 4> rawKnobs{};
    };

    // Per-track LFO of the live recovered mode (docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode))). Speed, depth and mix are the track's own
    // kit parameters 21..23 (LFOS, LFOD, LFOM): knobs 0..127, lockable. The rest are discrete.
    // enabled = the LFO is armed (it takes part in trigger service and may modulate); a disabled LFO
    // is inert. Only the live recovered mode plays it.
    struct MdLfoParameters
    {
        bool enabled = false;
        uint8_t destTrack = 0, destParam = 0;   // kit parameter 0..23 of any track
        uint8_t shape1 = 0, shape2 = 1, mode = 1; // shapes 0..5, mode 0 FREE / 1 TRIG / 2 HOLD
        float speed = 64, depth = 0, mix = 30;
        uint8_t destLayer = 0;   // Layers track (docs/MULTI.md): 0 = the track's own word, 1..3 = that word of layer 2..4 (destTrack is then ignored)
    };

    // FNA extra LFO of a track (docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact)); NOT Machinedrum-exact): the original LFO's shapes, modes and
    // speed law, plus a destination that reaches the extra words (param 24 + 3 * e + 0 speed / 1 depth / 2 mix),
    // optional tempo sync (0 free, 1..13 divisions) and an output slew (0..7). speed/depth/mix are lockable knobs.
    constexpr size_t extraLfoCount = 3;
    // Modulator type of an extra slot (docs/MIXER.md (Modulators (spec, 2026-10-29)); slot 1 is always the official LFO): 0 = the LFO model
    // above, 1 = the XY Animator (M2: `shape` 0..17, `size` 0..127, `rotation` 0..359, `play` 0 Follow / 1 Retrigger /
    // 2 Freeze, `output` 0 X / 1 Y for the destination; `sync` and the lockable `speed` / `depth` words are shared
    // with the LFO model, `mix` and the LFO fields are unused). The type list grows per milestone.
    // 2 = the Envelope (E1, docs/MODULAR-CHAIN.md section 9; engine/fnaModEnvelope.h): attack / hold / decay / sustain / release / vel knobs 0..127, curve -64..63, `play` is its
    // restart mode (0 Trig, 1 Legato, 2 Hold). The output is always X (0..1); `speed` and `mix` are unused, `depth` is the slot's depth word as for every type.
    // 3 = the MSEG (E2, docs/MODULAR-CHAIN.md section 9; engine/fnaModMseg.h): 2..16 breakpoints and the loop / sustain / mode fields in `mseg`, `play` is its restart mode (0 Trig, 1 Pattern, 2 Hold),
    // `sync` != 0 reads the points' times as beat ticks (48 per quarter) instead of milliseconds. The output is signed, level / 127.
    // 4 = Chaos (docs/MODULAR-CHAIN.md section 10; engine/fnaModChaos.h): a strange attractor (Lorenz, Chen, Rossler) as a source: `chaos` holds system / speed / constant / source / gap, `play` is its restart
    // mode (0 Free, 1 Trig, 2 Hold). The output is signed, one coordinate (or A - B) normalised to -1..1.
    enum class ModType : uint8_t { Lfo = 0, Animator = 1, Envelope = 2, Mseg = 3, Chaos = 4 };
    constexpr uint8_t modTypeCount = 5;
    using ModEnvelopeFields = mod::envelope::Fields;
    using ModMsegFields = mod::mseg::Fields;
    using ModChaosFields = mod::chaos::Fields;
    // An extra slot has no enable (Radek, 2026-10-29: "modulators should be ON"): it acts when its depth is above zero and
    // it has a target (destParam 0..32; noTarget = none, the default). A slot at depth 0 still runs its phase (free or
    // synced) so raising the depth later gives the output of a slot that ran all along; it skips its overlay and the
    // expensive part of its tick.
    // A further target of an extra slot (docs/MIXER.md (Modulators (spec, 2026-10-29)) M6, targets 1..3): its own destination, signed depth in knob
    // steps (-127..127; 0 = off, the sign inverts the outputs; not smoothed, not lockable) and output pick (0 X, 1 Y).
    struct MdModTarget
    {
        uint8_t destTrack = 0, destParam = 255;   // destParam 0..32, or 255 = none
        int8_t depth = 0;
        uint8_t output = 0;
        uint8_t destLayer = 0;   // Layers track: 0 = the track's own word, 1..3 = that word of layer 2..4
        bool live() const { return depth != 0 && destParam != 255; }
        bool operator==(const MdModTarget& o) const { return destTrack == o.destTrack && destParam == o.destParam && depth == o.depth && output == o.output && destLayer == o.destLayer; }
    };
    constexpr size_t modMoreTargetCount = 3;   // targets 1..3 (the primary target is the slot's own destination)
    struct MdExtraLfoParameters
    {
        static constexpr uint8_t noTarget = 255;
        uint8_t destTrack = 0, destParam = noTarget;   // destParam 0..32, or noTarget
        uint8_t shape1 = 0, shape2 = 1, mode = 1;
        uint8_t sync = 0, slew = 0;
        float speed = 64, depth = 0, mix = 30;
        uint8_t type = 0, shape = 3, size = 100, play = 0, output = 0;   // typed slots (M2); shape 3 = circle
        uint16_t rotation = 0;
        // M6: the primary target (destTrack, destParam, depth word, output) may be inverted; further targets 1..3 carry
        // their own depth and sign (more[k - 1]).
        bool invert = false;
        std::array<MdModTarget, modMoreTargetCount> more{};
        ModEnvelopeFields env{};   // the Envelope type's fields (type 2)
        ModMsegFields mseg{};      // the MSEG type's fields (type 3)
        ModChaosFields chaos{};    // the Chaos type's fields (type 4)
        uint8_t destLayer = 0;     // Layers track: the primary target's layer (0 = the track's own word, 1..3 = layer 2..4); the further targets carry their own
        bool primary() const { return depth > 0 && destParam != noTarget; }
        bool active() const
        {
            if(primary()) return true;
            for(const auto& t : more) if(t.live()) return true;
            return false;
        }
    };

    // Opt-in polyphony of a track (docs/SEQUENCER.md (Polyphonic voice pool)). voices == 1 is the established monophonic voice and never
    // touches the pool. The pool is global (voicePoolCapacity voices); voices is the cap of this track.
    constexpr size_t voicePoolCapacity = 64;
    enum class StealPolicy : uint8_t { Oldest = 0, Quietest = 1 };
    // The voice mode of a track (docs/POLYPHONY-AUDIT-2026-10-31.md section 8, Radek 2026-10-31). Mono: the established monophonic voice (the mono note
    // stack's legato / retrig / priority). Para (paraphonic): the voices' sources are summed and go through ONE chain per track (one filter, one amplifier
    // envelope, retriggered by the mono rules: a fresh note always, an overlapping note only in Retrig). Poly: every voice runs its source, amplifier
    // envelope, EQ, filters and distortion; the sample-rate reduction, the delay, the strip and the sends run once per track over the sum. Para and Poly
    // apply to the own poly machines (MI-*, VA-2, RG-*, EL-*, GR-*); a Monomachine machine plays its hardware POLY (one full voice chain per voice) in
    // both, and every other machine keeps the pool as it was (whole voices summed, one recovered chain).
    enum class VoiceMode : uint8_t { Mono = 0, Para = 1, Poly = 2 };
    struct PolyphonyParameters
    {
        uint8_t voices = 1;                      // 1..voicePoolCapacity; 1 = the machine's default: Mono for the recovered machines, the track budget for an own poly machine in Para / Poly
        StealPolicy steal = StealPolicy::Oldest;
        VoiceMode mode = VoiceMode::Poly;        // Poly by default: an own poly machine is polyphonic out of the box; Mono forces the monophonic voice
    };
    // Layers track (docs/MULTI.md): a track that plays up to four layers on one trig or note. A layer is a parameter record (the machine and its pages, held by
    // Engine::setLayerParameters for layers 2..4; layer 1 is the track's own record) plus the fields below. count 1 = a normal track (no layer code runs).
    enum class LayerMode : uint8_t { Layer = 0, Split = 1, Velocity = 2, RoundRobin = 3, Random = 4, Morph = 5, Chaos = 6 /* the track's attractor picks the layer of each note (x) and blends the layer levels (y) */ };
    constexpr size_t maxLayers = 4;
    struct LayerFields
    {
        uint8_t level = 100;                 // 0..127, 100 = unity (the MD mixer's scale)
        uint8_t pan = 64;                    // 0..127, 64 = centre (a balance: unity at the centre)
        int8_t transpose = 0;                // semitones, -48..48
        uint8_t keyLo = 0, keyHi = 127;      // key zone (Split)
        uint8_t velLo = 1, velHi = 127;      // velocity zone (Velocity)
        bool mute = false, solo = false;
        bool operator==(const LayerFields& o) const
        { return level == o.level && pan == o.pan && transpose == o.transpose && keyLo == o.keyLo && keyHi == o.keyHi && velLo == o.velLo && velHi == o.velHi && mute == o.mute && solo == o.solo; }
    };
    // The eight macros of a Layers track (docs/MULTI.md): Dynamic, Filter, Motion, Ensemble, Lo-fi, Character, Space, Morph. A macro is a value 0..127 and up to maxMacroMaps mappings
    // { layer 0..3 (layer 1..4), word, depth -127..127 }: at value v the word moves by depth * v / 127 knob steps (0 = no change). Words (the layer lane's): 0..7 the layer's machine knobs, 8..16 its
    // chain (AMD AMF EQF EQG FLTF FLTW FLTQ SRR DIST), 17 the layer level, 18 the layer pan, 19..66 the knobs of the layer's own effect nodes (docs/MODULAR-CHAIN.md 11d: 19 + node word,
    // node word = 8 x insert slot + the knob's display position, the C4 block; layer 1's are the track's nodes). The Morph macro (index 7) IS the morph value (`LayerParameters::morph`).
    constexpr size_t macroCount = 8, maxMacroMaps = 8, morphMacro = 7, macroNodeWord = 19, macroWordCount = 19 + 48;
    struct LayerMacroMap
    {
        uint8_t layer = 0, word = 0;
        int8_t depth = 0;
        bool operator==(const LayerMacroMap& o) const { return layer == o.layer && word == o.word && depth == o.depth; }
    };
    struct LayerMacro
    {
        uint8_t value = 0;                   // 0..127 (the Morph macro's value is LayerParameters::morph)
        uint8_t count = 0;                   // mappings in use, 0..maxMacroMaps
        std::array<LayerMacroMap, maxMacroMaps> maps{};
        bool operator==(const LayerMacro& o) const { return value == o.value && count == o.count && maps == o.maps; }
    };
    struct LayerParameters
    {
        uint8_t count = 1;                   // 1..maxLayers
        LayerMode mode = LayerMode::Layer;
        uint8_t morph = 0;                   // 0..127: the Morph mode's position across the layers (and the Morph macro's value)
        std::array<LayerFields, maxLayers> fields{};
        std::array<LayerMacro, macroCount> macros{};
        mod::chaos::Fields chaos{};          // the Chaos mode's attractor (system, speed, constant, gap; `source` is not read)
        [[nodiscard]] bool layered() const { return count >= 2; }
        // The sum, in knob steps, of what the macros add to `word` of layer `layer` (0..3): depth * value / 127 per mapping, rounded to the nearest. No allocation, a fixed loop.
        [[nodiscard]] int macroOffset(const size_t layer, const size_t word) const
        {
            int sum = 0;
            for(size_t m = 0; m < macroCount; ++m)
            {
                const auto& macro = macros[m];
                const int v = m == morphMacro ? int(morph) : int(macro.value);
                if(v == 0) continue;
                for(size_t k = 0; k < macro.count && k < maxMacroMaps; ++k)
                {
                    const auto& map = macro.maps[k];
                    if(map.layer == layer && map.word == word) sum += (int(map.depth) * v + (map.depth >= 0 ? 63 : -63)) / 127;
                }
            }
            return sum;
        }
        bool operator==(const LayerParameters& o) const { return count == o.count && mode == o.mode && morph == o.morph && fields == o.fields && macros == o.macros && chaos == o.chaos; }
    };
    // The voice budget (data, not code): the most voices one track may hold and the most the whole pool holds (never above voicePoolCapacity, the
    // preallocated slots). Changing it allocates nothing; a lower cap ends the surplus voices with a declick tail.
    struct VoiceBudget
    {
        uint8_t trackVoices = 16;
        uint8_t poolVoices = 64;
    };
    constexpr VoiceBudget defaultVoiceBudget{};
    // A voice stolen while a free slot exists fades out over this time (it keeps its slot until it is silent, so the new note starts in the free slot);
    // without a free slot it is cut with the 32-frame declick tail.
    constexpr float stealFadeSeconds = 0.003f;

    // The note stack of a monophonic track (docs/SEQUENCER.md (Mono note stack)): which held note sounds (Last, Low, High) and what an overlapping note does
    // to the envelopes (Legato: the pitch moves, nothing retriggers; Retrig: every new pitch retriggers). Played notes only (Event::liveNote), never a sequencer trig.
    struct MonoParameters
    {
        enum Priority : uint8_t { Last = 0, Low = 1, High = 2 };
        enum Mode : uint8_t { Legato = 0, Retrig = 1 };
        uint8_t priority = Last;
        uint8_t mode = Legato;
    };

    // The stages of a Machinedrum-style track chain that can be bypassed (TrackParameters::stageBypass). The first four are MdTrackBlockCandidate's own.
    namespace StageBypass
    {
        constexpr uint8_t Am = MdTrackBlockCandidate::bypassAm, Eq = MdTrackBlockCandidate::bypassEq, Filter = MdTrackBlockCandidate::bypassFilter,
                          Colour = MdTrackBlockCandidate::bypassColour, Sends = 16, All = 31;
    }

    struct TrackParameters
    {
		MachineType machine = MachineType::MdGndSinCandidate;
        struct MdTrackParameters
        {
            float amplitudeModDepth = 0, amplitudeModRate = 0;
            float filterFrequency = 0, filterWidth = 127, filterResonance = 0;
            float rateReduction = 0, drive = 0;
        } mdTrack{};
        struct MdMixerParameters
        {
            float volume = 100, level = 100, pan = 64, delaySend = 0, reverbSend = 0;
            // Explicit 44100 Hz research path; borrowed prepared waveform at control updates.
            bool generatedWavePan = false;
        } mdMixer{};
        MdLfoParameters mdLfo{};
        std::array<MdExtraLfoParameters, extraLfoCount> mdExtraLfo{};
        // The 0..127 knobs (positional, kit parameters 0..7) behind the selected machine's control records, when they were set
        // from knobs (the engine's set*Knobs, a raw lock, the JUCE interpreter). The live LFO needs them as the nominal word of
        // the parameter it modulates (docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode)), "Machine parameters"); a record set any other way leaves valid false and
        // the machine's parameters are then not modulated. The GND-SIN machine keeps its own (mdGndSinCandidate.rawKnobs).
        struct MdMachineKnobs
        {
            bool valid = false;
            std::array<uint8_t, 8> values{};
        } mdMachineKnobs{};
		MdGndSinCandidateParameters mdGndSinCandidate{};
        // Raw controls of GND-NS (DEC) and GND-IM (UP, UVAL, DOWN, DVAL); see MD-GND-NS.md / MD-GND-IM.md.
        struct MdGndFamilyParameters
        {
            GndNsRawSourceCandidate::Raw ns = GndNsRawSourceCandidate::defaultControls();
            GndImRawSourceCandidate::Raw im = GndImRawSourceCandidate::defaultControls();
            TrxBdCandidate::Raw trxBd = TrxBdCandidate::defaultControls();   // PTCH DEC RAMP RDEC STRT NOIS HARM CLIP
            TrxSdCandidate::Raw trxSd = defaultTrxSdControls();              // PTCH DEC BUMP BENV SNAP TONE TUNE CLIP
            TrxXtCandidate::Raw trxXt = TrxXtCandidate::defaultControls();   // PTCH DEC RAMP RDEC DAMP DIST DTYP
            TrxXtCandidate::Raw trxXc = TrxXtCandidate::defaultControls(TrxXtCandidate::Variant::Xc);   // the same seven for TRX-XC
            TrxRsCandidate::Raw trxRs = TrxRsCandidate::defaultControls();   // PTCH DEC DIST
            TrxB2Candidate::Raw trxB2 = defaultTrxB2Controls();              // PTCH DEC RAMP HOLD TICK NOIS DIRT DIST
            // One control record per EFM machine (indexed by EfmKind), the CPU writer's output for the eight knobs
            // (docs/DSP-MD.md (EFM family (FM drum machines) review)). The track's machine selects the record; the others keep their knobs.
            std::array<EfmControls, efmKindCount> efm = EfmLaws::defaultControlSets();
            TrxHatCandidate::Raw trxCh = defaultTrxChControls();   // GAP DEC HPF LPF MTAL
            TrxHatCandidate::Raw trxOh = defaultTrxOhControls();   // GAP DEC HPF LPF MTAL
            TrxCpCandidate::Raw trxCp = defaultTrxCpControls();   // CLPY TONE HARD RICH RATE ROOM RSIZ RTUN
            TrxCbCandidate::Raw trxCb = defaultTrxCbControls();   // PTCH DEC ENH DAMP TONE BUMP
            PiMaCandidate::Controls piMa = defaultPiMaControls();   // GRNS DEC GLEN SIZE HARD (effective words and the six CPU words)
            TrxCyCandidate::Raw trxCy = defaultTrxCyControls();   // RICH DEC TOP TTUN SIZE PEAK
            TrxMaCandidate::Raw trxMa = defaultTrxMaControls();   // ATT SUS REV DAMP RATL RTYP TONE HARD
            TrxClCandidate::Raw trxCl = defaultTrxClControls();   // PTCH DEC DUAL ENH TUNE CLIC
            MultiCandidate::Raw multi = MultiCandidate::defaultControls();   // PTCH DEC STRT VEL RR LOOP REL LVL (effective 14-bit words)
            WaveCandidate::Raw wave = WaveCandidate::defaultControls();      // PTCH DEC SCAN SENV ATK VEL FINE LVL
            MiPercControls miPerc = defaultMiPercControls();   // MI-NOIS, MI-PART, MI-STR, MI-MODL, MI-BD, MI-SD, MI-HH: PTCH DEC HARM TIMB MORP ATT|ALT FINE LVL each
            GranularCandidate::Raw granular = GranularCandidate::defaultControls();   // POSN SIZE DENS PTCH SPRD TEXT DEC LVL (GR-SMP and GR-WAVE)
            std::array<MiPlaitsRaw, miPlaitsSynthCount> miSynth = [] { std::array<MiPlaitsRaw, miPlaitsSynthCount> a; a.fill(MiVcfCandidate::defaultControls()); return a; }();   // the Plaits synth machines' PTCH DEC HARM TIMB MORP ACC FINE LVL, one set per machine (miSynthSlot)
            MiVaCandidate::Raw miVa = MiVaCandidate::defaultControls();   // PTCH DEC HARM TIMB MORP ATT FINE LVL (effective 14-bit words)
            miphys::PhysSource::Raw phys = miphys::PhysSource::defaultControls();   // the six physical-model machines share eight knob words (their own page each: RG-* PTCH STRC BRIG DAMP POSN DEC FINE LVL; EL-MODAL, EL-BOWED see fnaMiPhys.h)
            Va2Candidate::Raw va2 = Va2Candidate::defaultControls();   // VA-2: PTCH WAVE DETN CUT RES ENV DEC DRIV (14-bit words)
            ChaosCandidate::Raw chaos = ChaosCandidate::defaultControls();   // CHAOS: SYS PTCH CHAR AXIS DRFT SUB NOIS LVL (14-bit words)
            PartialsCandidate::Raw partials = PartialsCandidate::defaultControls();   // PARTIALS: PTCH SHAP STR CUT RES FORM COMB DCY (14-bit words)
            CircuitCandidate::Raw circuit = CircuitCandidate::defaultControls();   // CIRCUIT: BORD PTCH DAMP DRIV EXC CUT BITE LVL (14-bit words)
            std::array<FaustControls, fausttable::slotCount> faust = faustlaw::defaultSets();   // one knob record per Faust slot (fnaFaustTable.h; the .dsp defaults), the track machine picks its slot
            MmMachineCandidate::Raw mm = MmMachineCandidate::defaultControls(MmMachineCandidate::Kind::GndSin);   // the Monomachine machines' eight knobs (effective 14-bit words)
            // The sample player and the RAM recorder (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)): knobs, source slot, buffer, fine positions.
            MdSampleParameters mdSample{};
            TrxS2Candidate::Raw trxS2 = defaultTrxS2Controls();   // PTCH DEC NOIS NDEC POWR TUNE NTUN NTYP
            E12BdCandidate::Controls e12Bd = defaultE12BdControls();   // PTCH DEC SNAP SPLN STRT RTRG RTIM BEND (effective words and the ten writer words)
            // PTCH DEC HP HPQ STRT RTRG RTIM BEND of every single-sample E12 machine, one slot each (e12SingleSlot)
            std::array<E12SingleCandidate::Controls, e12SingleSlotCount> e12Single = defaultE12SingleSlots();
            // PTCH DEC HP (RING | RATL | BELL | REAL | SLEW | BC) STRT RTRG RTIM BEND of every pair E12 machine, one slot each (e12PairSlot)
            std::array<E12PairCandidate::Controls, e12PairSlotCount> e12Pair = defaultE12PairSlots();
            PiBdCandidate::Raw piBd = defaultPiBdControls(PiFnaTables::defaultControlTable());   // PTCH DEC HARD HAMR TENS DAMP
            // The later P-I machines (the CPU words of each; the knobs in the order of the CPU writer, docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)).
            PiMtCandidate::Raw piMt = defaultPiMtControls(PiMtCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiMlCandidate::Raw piMl = defaultPiMlControls(PiMlCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiSdCandidate::Raw piSd = defaultPiSdControls(PiSdCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiRcCandidate::Raw piRc = defaultPiRcControls(PiRcCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiCcCandidate::Raw piCc = defaultPiCcControls(PiCcCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiHhCandidate::Raw piHh = defaultPiHhControls(PiHhCandidate::Tables::fromView(PiFnaTables::defaultView()));
            PiRsCandidate::Raw piRs = defaultPiRsControls(PiRsCandidate::Tables::fromView(PiFnaTables::defaultView()));
            // One control record per INP routine (indexed by InpCandidate::Kind: G, F, E; the A and B machines of a routine share
            // it): the effective knob words and the CPU writer's words y1..y8 (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review)).
            std::array<InpCandidate::Controls, InpCandidate::kindCount> inp = defaultInpControlSets();
        } mdGndFamily{};
        bool muted = false;
        bool solo = false;
        uint8_t chokeGroup = 0;
        int8_t chokeTarget = -1;
        int8_t triggerTarget = -1;
        // The EQ knobs (kit parameters 10 and 11, 0..127): the recovered track chain reads them.
        float eqFrequency = 64.0f;
        float eqGain = 64.0f;
        PolyphonyParameters polyphony{};
        LayerParameters layers{};              // Layers track (count 1 = a normal track)
        MonoParameters mono{};
        // K4 real stage bypass (docs/UI.md (Kit page UX, v2: the Kit page with the sampler merged (2026-10-24)) section 4.4): bits of StageBypass. A bypassed stage is not in the signal path. A track setting: not
        // lockable, not a control word, saved with the project. 0 = every stage on.
        uint8_t stageBypass = 0;
        // Modular chain C5: the order the four stages run in, the Lehmer index of MdTrackBlockCandidate::orderOf (0 = the original order AM, EQ, filter, colour). A track setting like stageBypass; it travels in the
        // same command word (stage-bypass = mask + 32 * order), see fnaApplier.cpp.
        uint8_t stageOrder = 0;
        // Every stage swappable (docs/MODULAR-CHAIN.md 11b): the effect nodes (the track's inserts, a layer's own list) that run among the four stages: nodesBefore[k] = how many
        // run before the stage at order position k (non-decreasing; MdTrackBlockCandidate::Split). All zero = every node after the stages (the track's in the mix graph, as before).
        // Travels in the stage-bypass word (fnaApplier.cpp). A change of a playing track waits for the bottom of the 10 ms dip, like a stage order.
        std::array<uint8_t, 4> nodesBefore{};
        // FNA extension effects of the track (fnaExtraFx.h, docs/MIXER.md (Extra effects for 1.0)): Punch insert, Duck, AUX send.
        fx::TrackFx fx{};
    };

    // One slot model (docs/MIXER.md (Modulators) "One slot model", 2026-10-31): every track has Mod 1..4. An MD-chain track runs Mod 1 (the
    // official LFO, mdLfo) and Mod 2..4 (mdExtraLfo[0..2]) in MdControlPass; an MM-chain track (hasMmChain) has the Monomachine's LFO 1..3 as
    // Mod 1..3 and its Mod 4 is mdExtraLfo[mmModExtra], run by the track's Monomachine control (fnaMmControl.h) onto its own words: destParam and
    // the further targets' destParam name a smoothed word 0..32 there (MmTrackControl::modWordCount), 255 = none; destTrack is not read.
    // syncMmMod writes that slot into the Monomachine record of the track (mdGndFamily.mm.mod); every path that changes the slot calls it.
    constexpr size_t mmModExtra = 2;
    // The perfect generator (2026-11-08): Mod 2 and Mod 3 of an MM-chain track (mdExtraLfo[0], [1]) run in the Monomachine control too (three typed slots); a slot's
    // target may name a layer word (destLayer / more[k].destLayer 1..3, word 0..18) of a Layers track, read by the engine's layer lanes (MmTrackControl::layerOverlay).
    inline void syncMmMod(TrackParameters& p)
    {
        for(size_t e = 0; e < MmTrackControl::modSlots; ++e)
        {
            MmTrackControl::ModConfig c{};
            if(hasMmChain(p.machine))
            {
                const auto& x = p.mdExtraLfo[e];
                const auto knob = [](const float v) { return uint8_t(std::isfinite(v) ? std::clamp(int(std::lround(v)), 0, 127) : 0); };
                const auto word = [](const uint8_t w, const uint8_t layer) { return uint8_t(layer > 0 ? (w < MmTrackControl::layerWordEnd ? w : 255) : w < MmTrackControl::modWordCount || nodemod::isNodeParam(w) ? w : 255); };
                c.type = x.type; c.shape1 = x.shape1; c.shape2 = x.shape2; c.mode = x.mode; c.sync = x.sync; c.slew = x.slew;
                c.shape = x.shape; c.size = x.size; c.play = x.play; c.rotation = x.rotation;
                c.speed = knob(x.speed); c.depth = knob(x.depth); c.mix = knob(x.mix); c.invert = x.invert; c.env = x.env; c.mseg = x.mseg; c.chaos = x.chaos;
                c.targets[0] = {word(x.destParam, x.destLayer), 0, x.output, x.destLayer};
                for(size_t k = 0; k < x.more.size(); ++k) c.targets[k + 1] = {word(x.more[k].destParam, x.more[k].destLayer), x.more[k].depth, x.more[k].output, x.more[k].destLayer};
            }
            p.mdGndFamily.mm.mod[e] = c;
        }
    }

    // Remembers the knobs a machine record was built from (see TrackParameters::mdMachineKnobs); returns them unchanged so a
    // call can wrap the knob list of a fromKnobs(...) call.
    template<size_t N>
    inline const std::array<double, N>& recordMachineKnobs(TrackParameters& parameters, const std::array<double, N>& knobs)
    {
        parameters.mdMachineKnobs = {};
        parameters.mdMachineKnobs.valid = true;
        for(size_t i = 0; i < N && i < parameters.mdMachineKnobs.values.size(); ++i)
            parameters.mdMachineKnobs.values[i] = uint8_t(std::clamp(std::llround(knobs[i]), 0ll, 127ll));
        return knobs;
    }

	struct StereoFrame
	{
		float left = 0.0f;
		float right = 0.0f;
	};

	// Stable, host-neutral identifiers for bounded per-step parameter locks.
	// The UI maps descriptor IDs to this set; the audio callback receives only
	// these numeric events and never parses strings.
	// Ids are part of the wire contract and never renumbered. The FNA prototype locks that played the deleted kick and sample
	// machines and the prototype track chain (ids 4..20: sample region and rate, level, pan, sends, drive, AM, EQ, filters, rate
	// reduction) were removed with the legacy engine; their ids stay unused and are refused (isLockParameter).
	enum class LockParameter : uint8_t
	{
		Frequency = 0,
		PitchRamp = 1,
		Decay = 2,
		PitchRampDecay = 3,
		EqFrequency = 21,
		EqGain = 22,
        MdAmplitudeModDepth = 23,
        MdAmplitudeModRate = 24,
        MdFilterFrequency = 25,
        MdFilterWidth = 26,
        MdFilterResonance = 27,
        MdRateReduction = 28,
        MdDrive = 29,
        MdVolume = 30,
        MdPan = 31,
        MdDelaySend = 32,
		MdReverbSend = 33,
        // fna.gnd.raw-lock.v1: nominal integer PTCH/DEC/RAMP/RDEC knobs.
        // IDs 0..33 retain their existing physical/track/mixer meanings.
        MdGndPitch = 34,
        MdGndDecay = 35,
        MdGndRamp = 36,
        MdGndRampDecay = 37,
        // Live LFO knobs (kit parameters 21..23), nominal integers 0..127.
        MdLfoSpeed = 38,
        MdLfoDepth = 39,
        MdLfoMix = 40,
        // Positional machine slots 4..7 (slots 0..3 are MdGndPitch..MdGndRampDecay): TRX-BD STRT NOIS HARM CLIP.
        MdMachineSlot4 = 41,
        MdMachineSlot5 = 42,
        MdMachineSlot6 = 43,
        MdMachineSlot7 = 44,
        // FNA extension of the sample player (not in the original): START / END in sample frames, -1 = the knob law.
        MdSampleStartFine = 45,
        MdSampleEndFine = 46,
        // Sound lock (docs/SEQUENCER.md (Sequencer features on top of the exact Machinedrum sequencer)): the sample player plays user slot `value` (1..) for this trig only; the next trig is back on the
        // track's own source. A value that is not a loaded slot is ignored.
        MdSampleSlot = 47,
        // MIDI locks (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands), 2026-10-29): the per-step lanes every machine understands. Velocity 1..127 is the sequencer's (it scales the
        // trig's accent word and float velocity); Bend -8192..8191, Mod 0..127 (CC1) and Pressure 0..127 are turned by the engine into track state (the
        // bend of the voice's pitch ratio) or into an ordinary lock on the track's routed target. They never enter the runtime lock mask.
        MidiVelocity = 48, MidiBend = 49, MidiMod = 50, MidiPressure = 51,
        MidiLockFirst = 48, MidiLockLast = 51,
        // FNA extra LFOs 1..3 (docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact))): speed, depth, mix per extra, 53 + 3 * e + {0, 1, 2}.
        MdExtraLfo1Speed = 53, MdExtraLfo1Depth = 54, MdExtraLfo1Mix = 55,
        MdExtraLfo2Speed = 56, MdExtraLfo2Depth = 57, MdExtraLfo2Mix = 58,
        MdExtraLfo3Speed = 59, MdExtraLfo3Depth = 60, MdExtraLfo3Mix = 61,
        // FNA extension effects (docs/MIXER.md (Extra effects for 1.0)): knobs 0..127. 47..63 are taken (53..61 by the extra LFOs); the
        // per-track lock mask is 128 bits wide since these were added.
        PunchAttack = 64, PunchSustain = 65, PunchSpeed = 66, PunchClip = 67, PunchMix = 68,
        DuckDepth = 69, DuckRelease = 70, AuxSend = 71,   // 69 and 70 retired 2026-10-24 (the per-track Duck): reserved so the codes above keep their numbers
        // The Monomachine track page (docs/MACHINES.md (Monomachine page locks)): the sequencer locks the pages SYN AMP FLT EFX LFO1..3 (the Monomachine has no lock page for the
        // multi envelope). SYN locks are the raw machine slots 34..37 and 41..44; the others are 72 + index: AMP ATK..PORT 0..7, FLT BASE..WOFS 8..15,
        // EFX EQF..DWID 16..23, then LFO 1..3 with PAGE DEST TRIG WAVE MULT SPEED INTL DEPTH at 24 + 8 * lfo + field.
        MmPageLockFirst = 72, MmPageLockLast = 119,
        // The Monomachine note sequencer (docs/MACHINES.md (Monomachine note sequencer)): per step the note (MIDI 0..127; no lock = the C4 the track always played), the note length in steps
        // (0 = no NOTE OFF, 1..64 = the NOTE OFF that many steps after the trig) and up to five more chord notes. The sequencer reads these locks itself and turns
        // them into the trig's pitch, a NoteOff event and extra trigs; they never reach the engine as parameter locks.
        MmNote = 120, MmNoteLength = 121, MmChord1 = 122, MmChord5 = 126,
        MmNoteLockFirst = 120, MmNoteLockLast = 126,
        // The performance crossfader (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat)): a global position 0..127 held for the step; the next trig of the track puts it back to the performer's.
        PerfCrossfader = 127,
        // The kit words of a Machinedrum MID or CTR track (docs/DSP-MD.md (MID and CTR machines (review record))): parameter p (0..23) is 160 + p. The sequencer carries them like any lock;
        // the engine hands them to the control machine of the track (they never reach the track's own parameters).
        MdControlLockFirst = 160, MdControlLockLast = 183,
        // The knobs of the chain's effect nodes (docs/MODULAR-CHAIN.md 11d, "everything mappable"): node word w (0..47 = 8 x insert slot + the knob's display position,
        // the C4 node word block, fnaNodeMod.h) is 184 + w; the value is the knob's grid value 0..127. Like the MID / CTR words they never enter the 128-bit mask:
        // the engine keeps them per track (and per layer lane) for the trig and puts the project's value back at the next trig.
        NodeLockFirst = 184, NodeLockLast = 231,
        // The perfect generator (2026-11-08): the strip's spatial depth as a step lock (docs/MIXER.md "Spatial depth"), grid 0..127 (Distance 0 near .. 127 far, Height 64 level).
        // Like the node knobs they never enter the 128-bit mask: the engine holds the trig's value on the strip (it glides there) and puts the project's back at the next trig.
        StripDistanceLock = 232, StripHeightLock = 233
	};

    // The MID / CTR kit-word locks 160..183 and their kit parameter 0..23.
    constexpr bool isMdControlLockParameter(const LockParameter parameter)
    {
        return parameter >= LockParameter::MdControlLockFirst && parameter <= LockParameter::MdControlLockLast;
    }
    constexpr unsigned mdControlLockIndex(const LockParameter parameter) { return unsigned(parameter) - unsigned(LockParameter::MdControlLockFirst); }
    // The node-knob locks 184..231 and their node word 0..47 (11d).
    constexpr bool isNodeLockParameter(const LockParameter parameter) { return parameter >= LockParameter::NodeLockFirst && parameter <= LockParameter::NodeLockLast; }
    constexpr unsigned nodeLockWord(const LockParameter parameter) { return unsigned(parameter) - unsigned(LockParameter::NodeLockFirst); }
    constexpr bool isStripLockParameter(const LockParameter parameter) { return parameter == LockParameter::StripDistanceLock || parameter == LockParameter::StripHeightLock; }

    // The lock ids that exist: 0..3 (the GND-SIN physical locks), 21..47 and 53..61 (Machinedrum kit words, LFOs, sample fine positions, the sound
    // lock), 48..51 (the MIDI lanes), 64..71 (the extension effects), 72..127 (Monomachine pages and notes, the crossfader), 160..183 (MID / CTR).
    // Every other id belongs to a deleted prototype or is unassigned.
    constexpr bool isLockParameter(const LockParameter parameter)
    {
        const unsigned id = unsigned(parameter);
        return id <= 3 || (id >= 21 && id <= 51) || (id >= 53 && id <= 61) || (id >= 64 && id <= unsigned(LockParameter::PerfCrossfader)) || isMdControlLockParameter(parameter) || isNodeLockParameter(parameter) || isStripLockParameter(parameter);
    }
    // The MIDI lanes 48..51 (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)): Velocity is read by the sequencer, Bend / Mod / Pressure by the engine; none is a track parameter.
    constexpr bool isMidiLockParameter(const LockParameter parameter)
    {
        return parameter >= LockParameter::MidiLockFirst && parameter <= LockParameter::MidiLockLast;
    }

    // The Monomachine page locks 72..119 and their index 0..47 (0..23 the AMP, FLT and EFX words, 24..47 the LFO parameters).
    constexpr bool isMmPageLockParameter(const LockParameter parameter)
    {
        return parameter >= LockParameter::MmPageLockFirst && parameter <= LockParameter::MmPageLockLast;
    }
    // The note sequencer locks 120..126: read by the sequencer, never applied to a track.
    constexpr bool isMmNoteLockParameter(const LockParameter parameter)
    {
        return parameter >= LockParameter::MmNoteLockFirst && parameter <= LockParameter::MmNoteLockLast;
    }
    constexpr size_t mmPageLockIndex(const LockParameter parameter) { return size_t(parameter) - size_t(LockParameter::MmPageLockFirst); }

    // The extension-effects locks (fnaExtraFx.h): Punch ATK..MIX and the AUX send (69 and 70, the retired Duck, are refused).
    constexpr bool isFxLockParameter(const LockParameter parameter)
    {
        return (parameter >= LockParameter::PunchAttack && parameter <= LockParameter::PunchMix) || parameter == LockParameter::AuxSend;
    }

    constexpr uint32_t rawGndControlVersion = 1;

    constexpr bool isRawGndLockParameter(const LockParameter parameter)
    {
        return (parameter >= LockParameter::MdGndPitch && parameter <= LockParameter::MdGndRampDecay) ||
               (parameter >= LockParameter::MdMachineSlot4 && parameter <= LockParameter::MdMachineSlot7);
    }

    // Positional slot 0..7 of a raw machine lock (-1 for any other lock).
    constexpr int rawGndLockSlotIndex(const LockParameter parameter)
    {
        if(parameter >= LockParameter::MdGndPitch && parameter <= LockParameter::MdGndRampDecay)
            return int(parameter) - int(LockParameter::MdGndPitch);
        if(parameter >= LockParameter::MdMachineSlot4 && parameter <= LockParameter::MdMachineSlot7)
            return 4 + int(parameter) - int(LockParameter::MdMachineSlot4);
        return -1;
    }

    // Machines whose parameters are the CPU writer's positional laws on 14-bit words (TRX, EFM, P-I, INP, E12 and the rest after
    // GND-EMPTY): each parameter owns its control words, so one word can change on its own (setWord). GND-SIN/NS/IM and the two
    // sample machines have their own paths.
    constexpr bool isWordMachine(const MachineType machine) { return machine >= MachineType::MdTrxBdCandidate && !isMdSampleMachine(machine); }

    // The kit parameter (0..23, then 24..32 for the FNA extra LFOs) a lock acts on, or -1 when the lock is not a kit word
    // (physical parameters, sample fine positions, LEVEL). Slides act on these words only (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)).
    constexpr int mdKitParameter(const LockParameter parameter)
    {
        if(parameter >= LockParameter::MdGndPitch && parameter <= LockParameter::MdGndRampDecay)
            return int(parameter) - int(LockParameter::MdGndPitch);
        if(parameter >= LockParameter::MdMachineSlot4 && parameter <= LockParameter::MdMachineSlot7)
            return 4 + int(parameter) - int(LockParameter::MdMachineSlot4);
        switch(parameter)
        {
        case LockParameter::MdAmplitudeModDepth: return 8;
        case LockParameter::MdAmplitudeModRate: return 9;
        case LockParameter::EqFrequency: return 10;
        case LockParameter::EqGain: return 11;
        case LockParameter::MdFilterFrequency: return 12;
        case LockParameter::MdFilterWidth: return 13;
        case LockParameter::MdFilterResonance: return 14;
        case LockParameter::MdRateReduction: return 15;
        case LockParameter::MdDrive: return 16;
        case LockParameter::MdVolume: return 17;
        case LockParameter::MdPan: return 18;
        case LockParameter::MdDelaySend: return 19;
        case LockParameter::MdReverbSend: return 20;
        case LockParameter::MdLfoSpeed: return 21;
        case LockParameter::MdLfoDepth: return 22;
        case LockParameter::MdLfoMix: return 23;
        default: break;
        }
        if(parameter >= LockParameter::MdExtraLfo1Speed && parameter <= LockParameter::MdExtraLfo3Mix)
            return 24 + int(parameter) - int(LockParameter::MdExtraLfo1Speed);
        return -1;
    }

    // fna.gnd.raw-lock.v1 slots are positional machine parameters: GND-SIN PTCH/DEC/RAMP/RDEC,
    // GND-NS DEC (slot 0 only), GND-IM UP/UVAL/DOWN/DVAL.
    inline bool acceptsRawGndLocks(const TrackParameters& parameters)
    {
        return (parameters.machine == MachineType::MdGndSinCandidate && parameters.mdGndSinCandidate.rawSource) ||
               parameters.machine == MachineType::MdGndNsCandidate || parameters.machine == MachineType::MdGndImCandidate ||
               parameters.machine == MachineType::MdTrxBdCandidate || parameters.machine == MachineType::MdTrxSdCandidate ||
               parameters.machine == MachineType::MdTrxXtCandidate || parameters.machine == MachineType::MdTrxXcCandidate ||
               parameters.machine == MachineType::MdTrxRsCandidate || parameters.machine == MachineType::MdTrxB2Candidate ||
               isEfmMachine(parameters.machine) || isPiMachine(parameters.machine) || isInpMachine(parameters.machine) ||
               parameters.machine == MachineType::MdTrxChCandidate ||
               parameters.machine == MachineType::MdTrxOhCandidate ||
               parameters.machine == MachineType::MdTrxCpCandidate ||
               parameters.machine == MachineType::MdTrxCbCandidate ||
               parameters.machine == MachineType::MdTrxCyCandidate ||
               parameters.machine == MachineType::MdTrxMaCandidate ||
               parameters.machine == MachineType::MdTrxClCandidate ||
               parameters.machine == MachineType::MdTrxS2Candidate || isMiVaMachine(parameters.machine) || isMiSynthMachine(parameters.machine) || isMiPhysMachine(parameters.machine) || isMiPercMachine(parameters.machine) || isFaustMachine(parameters.machine) || isCircuitMachine(parameters.machine) || isVa2Machine(parameters.machine) || isPartialsMachine(parameters.machine) || isChaosMachine(parameters.machine) || isMultiMachine(parameters.machine) || isMmMachine(parameters.machine) ||
               isE12Machine(parameters.machine) || isMdSampleMachine(parameters.machine);
    }

    // Number of positional raw lock slots (MdGndPitch..) the track's machine reads.
    // The one machine table (refactor 4): C ABI ids, names, knob counts and the idle-freeze list; it needs the predicates and candidate constants above.
}
#include "fnaMachineTable.h"
namespace fna
{
    inline uint32_t rawGndLockSlots(const TrackParameters& parameters)
    {
        if(!acceptsRawGndLocks(parameters)) return 0;
        return machineTable::knobCount(parameters.machine);   // the positional knob count of the machine (fnaMachineTable.h; 4 for the GND defaults)
    }

    inline bool validRawGndKnobValue(const float value)
    {
        return std::isfinite(value) && value >= 0.0f && value <= 127.0f && std::floor(value) == value;
    }

    struct Event
    {
        // NoteOff is appended: it only means something to a polyphonic track (docs/SEQUENCER.md (Polyphonic voice pool)).
        // Tick, SlideStart and KitLoad come only from the Machinedrum-mode sequencer (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)): Tick is one
        // sequencer clock tick, SlideStart arms a parameter slide, KitLoad is a linked-kit load one tick before a pattern.
        // They are ignored by every path that has no control clock, and refused from outside (Session::validResearchEvent).
        enum class Type : uint8_t { ResetTrackParameters, SetParameterLock, Trigger, Mute, AllNotesOff, NoteOff,
                                    Tick, SlideStart, KitLoad };

        uint64_t frame = 0;
        uint8_t track = 0;
        Type type = Type::Trigger;
        float velocity = 1.0f;
		LockParameter parameter = LockParameter::Frequency;
		float value = 0.0f;
        // Trigger/NoteOff on a polyphonic track: the note id that a NoteOff matches (-1 = none, never matched)
        // and the pitch offset of the new voice in semitones. Monophonic tracks ignore both.
        int16_t note = -1;
        float semitones = 0.0f;
        // Trigger of the Machinedrum-mode sequencer: the velocity word V of the original mixer writer (-128 plain trig,
        // 128 + 2 * accent amount for an accented one); 0 = not a sequencer trig (a note: `velocity` rules, as before).
        // SlideStart: `parameter`/`value` are the locked parameter and its start value s (0..127), `endValue` the next
        // trig's lock value e or -1 for "the working-kit value read when the slide starts", `ticks` the tick count N.
        // KitLoad: `value` is the kit number.
        int16_t mdVelocity = 0;
        float endValue = -1.0f;
        uint16_t ticks = 0;
        // Trigger of the Monomachine note sequencer: bit 0 marks a chord note (only a polyphonic track plays it; the original plays chords in POLY mode only).
        // `note` and `semitones` carry the step's pitch (note - 60). NoteOff of a Monomachine track releases the track's amplifier envelope(s).
        uint8_t flags = 0;
        // SetParameterLock of a Layers track (docs/MULTI.md): 0 = the track's own record (layer 1), 1..3 = layer 2..4 (the lock shapes that layer's next notes only).
        uint8_t layer = 0;
        static constexpr uint8_t chordNote = 1;
        // NoteOff of a trig that is also a NOTE OFF step: the pitch word and the filter envelope reset are written, then the amplifier releases (no attack).
        static constexpr uint8_t releaseTrig = 2;
        // Trigger of an arpeggiator note after the first: `ticks` is the mask of the envelopes it fires again (bit 0 AMP, 1 FLT, 2 LFO); the pitch always changes.
        static constexpr uint8_t partialTrig = 4;
        // With partialTrig, a step that does not fire the amplifier's envelope: it changes the voice that sounds and starts none.
        static constexpr uint8_t quietTrig = 32;
        // Trigger / NoteOff of a multi-trig note (Session::multiTrigNote): besides the note, a Monomachine track starts (note on) or releases (note off) its multi envelope.
        static constexpr uint8_t multiTrig = 8;
        // A played note (keyboard, MIDI, note-on / note-off commands): on a monophonic track it goes through the note stack (MonoParameters). Sequencer trigs never carry it.
        static constexpr uint8_t liveNote = 16;
        // A Monomachine trig that stays on its track: the sequencer trigs the tracks behind TRIG POS itself, or it is a later note of an arpeggiator.
        static constexpr uint8_t noForward = 64;
    };

    // A counter the audio thread increments and any thread reads. Copyable (the engine is copied when a session is re-prepared).
    struct RelaxedCounter
    {
        std::atomic<uint32_t> value{0};
        RelaxedCounter() = default;
        RelaxedCounter(const RelaxedCounter& _other) : value(_other.get()) {}
        RelaxedCounter& operator=(const RelaxedCounter& _other) { value.store(_other.get(), std::memory_order_relaxed); return *this; }
        void add(const uint32_t _n = 1) { value.fetch_add(_n, std::memory_order_relaxed); }
        [[nodiscard]] uint32_t get() const { return value.load(std::memory_order_relaxed); }
    };

    // `isfinite ? clamp : 0`, counted (review C2). std::min(max, NaN) returns max, so a plain clamp turns a NaN voice sample into full-scale DC.
    inline float finiteClamp(const float _value, const float _minimum, const float _maximum, RelaxedCounter& _counter)
    {
        if(!std::isfinite(_value)) { _counter.add(); return 0.0f; }
        return std::max(_minimum, std::min(_maximum, _value));
    }

    class Engine
    {
    public:
        // The engine runs on one fixed 44,100 Hz internal clock (the Session converts the host rate). Allocates the shared generated
        // wave, the P-I delay memory and the voice pool. Call off the audio thread. Any other rate, an invalid track count or a
        // track that cannot run at 44,100 Hz returns false before mutation. Allocation failure may throw; this is not a render API.
        static constexpr double internalRate = 44100.0;
        // _busCapacity is the number of mixer buses (and host output pairs) the graph can hold; allocated here, never in render.
        static constexpr size_t defaultBusCapacity = 16;
        bool prepare(double _sampleRate = internalRate, size_t _trackCount = trackGroupSize, size_t _busCapacity = defaultBusCapacity);
        // Number of tracks of the prepared engine (8, 16, 32 or 64; fixed at prepare, 16 before it).
        [[nodiscard]] size_t trackCount() const { return m_trackCount; }
        // The Monomachine chain of a track of the second group (tracks 16..31 of a 32-track edition), docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 6. Machine
        // Invalid track or machine controls return false without mutation. Valid selection/edits do not allocate or throw.
        // The first accepted call for a track routes it through the recovered chain and mixer (a track never given parameters is silent).
		bool setTrackParameters(size_t _track, const TrackParameters& _parameters);
        // Layers track (docs/MULTI.md): the parameter record of layer 2..4 (layer index 1..3; layer 1 is the track's own record). Control side, between blocks, allocation-free.
        // Voices already sounding keep the record they started with. False: bad track, layer index or record.
        bool setLayerParameters(size_t _track, size_t _layer, const TrackParameters& _parameters);
        [[nodiscard]] const TrackParameters& layerParameters(size_t _track, size_t _layer) const { return m_layerParams[_track < maxTrackCount ? _track : 0][_layer >= 1 && _layer < maxLayers ? _layer - 1 : 0]; }
        // Sounding pool voices of one layer (0..3) of a Layers track; layerAtRest: that layer's bus rests below hearing (no voice of it renders or sums).
        [[nodiscard]] size_t layerVoices(size_t _track, size_t _layer) const;
        [[nodiscard]] bool layerAtRest(size_t _track, size_t _layer) const { return _track < maxTrackCount && _layer < maxLayers && (m_layerState[_track].rest >> _layer & 1u) != 0; }
        // Narrow mixer entry points (review H2): touch only mdMixer / muted / solo of one configured track and re-run only the mixer
        // update (or the gates). False (nothing changed) for an unconfigured track or a non-finite value; the caller then uses the broad path.
        // A value held by a p-lock stays with the lock. No allocation.
        bool setTrackMixer(size_t _track, float _volume, float _level, float _pan, float _delaySend, float _reverbSend);
        bool setTrackMuteSolo(size_t _track, bool _muted, bool _solo);
        // Narrow chain entry point: the nine chain knobs (AMD AMF EQF EQG FLTF FLTW FLTQ SRR DIST, 0..127) of one configured track. Touches only those words and the live word sync,
        // no machine reapply and no transition restart (a knob move used to re-run the whole track configure). A word held by a p-lock stays with the lock. False: nothing changed.
        bool setTrackChain(size_t _track, const std::array<float, 9>& _knobs);
        // Mixer buses (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 2, M2). A destination is MixGraph::toMain, a bus index, or MixGraph::pairDest(p) (a host
        // output pair, read with busPair()). Control rate, between blocks: routes fade, nothing allocates. mixerRoute returns 1 accepted,
        // 0 refused, -1 route-cycle (the old routing stays).
        bool addBus(size_t _bus) { return m_mixGraph.addBus(_bus); }
        bool removeBus(size_t _bus) { return m_mixGraph.removeBus(_bus, smoothingFrames()); }
        int mixerRoute(bool _sourceIsBus, size_t _source, int32_t _dest) { return m_mixGraph.requestRoute(_sourceIsBus, _source, _dest, smoothingFrames()); }
        bool setBusMixer(size_t _bus, float _level, float _pan) { return m_mixGraph.setBusMixer(_bus, _level, _pan, smoothingFrames()); }
        bool setBusParam(size_t _bus, uint32_t _param, float _value) { return m_mixGraph.setBusParam(_bus, _param, _value, smoothingFrames()); }   // 0 level, 1 pan, 2 mute, 3 solo
        [[nodiscard]] bool busActive(size_t _bus) const { return m_mixGraph.busActive(_bus); }
        // Sends and returns (M3). Send slot s of a track, bus or return feeds return s; a return is a node of the graph with a processor of
        // a registry kind (fnaMixRegistry.h), added and removed at control rate. mixerSend returns 1 accepted, 0 refused, -1 route-cycle.
        // A level below 0 keeps the level (the pre flag alone changes). Slots 0 and 1 of a track take their level from setTrackMixer.
        bool addReturn(size_t _return, uint16_t _kind, bool _pinned = false) { return m_mixGraph.addReturn(_return, _kind, _pinned); }
        bool removeReturn(size_t _return) { return m_mixGraph.removeReturn(_return, smoothingFrames()); }
        // A registry parameter of a return kind (KindSpec::params, M4): false for an unused return, an unknown id or a non-finite value.
        bool setReturnParam(size_t _return, uint16_t _param, float _value)
        {
            if(!m_mixGraph.returnActive(_return) || !std::isfinite(_value)) return false;
            if(_param == mix::returnLowCutId) return m_mixGraph.setReturnLowCut(_return, _value);   // P8: a parameter of the return strip, on every kind
            const auto* row = mix::findKind(m_mixGraph.kindOf(m_mixGraph.returnNode(_return)));
            auto* processor = m_mixGraph.processor(m_mixGraph.returnNode(_return));
            if(!row || !processor) return false;
            for(uint8_t i = 0; i < row->paramCount; ++i)
                if(row->params[i].id == _param)
                {
                    const float v = std::clamp(_value, row->params[i].min, row->params[i].max);
                    processor->setParam(_param, v); m_mixGraph.noteReturnParam(_return, i, v);
                    return true;
                }
            return false;
        }
        // The session tempo for tempo-synced return kinds (M28 Tape Echo). Control rate, between blocks.
        void setMixerTempo(double _bpm) { m_mixGraph.setTempo(_bpm); }
        // The song position in beats at the first frame of the next block, for the grid-synced inserts (Repeat). Control rate, once per block before the tracks render.
        void setMixerBeat(double _beats) { m_mixGraph.setBeat(_beats); }
        [[nodiscard]] bool returnActive(size_t _return) const { return m_mixGraph.returnActive(_return); }
        int mixerSend(bool _sourceIsBus, size_t _source, size_t _slot, float _level, bool _pre) { return m_mixGraph.setSend(_sourceIsBus, _source, _slot, _level, _pre, smoothingFrames()); }
        int mixerSendFactor(bool _sourceIsBus, size_t _source, size_t _slot, float _factor, bool _pre) { return m_mixGraph.setSendFactor(_sourceIsBus, _source, _slot, _factor, _pre, 0); }
        // Analog summing (M5): the Console7 encode on every out edge, the decode of every sum. Drive -12..+6 dB. Control rate; off by default in the
        // engine, the hosts turn it on (one engine: this is the Drive control of the master Summing slot, not a model switch).
        void setSumming(bool _on, float _driveDb) { m_mixGraph.setSumming(_on, _driveDb); }
        [[nodiscard]] uint32_t busInsertLatencyFrames() const { return m_mixGraph.insertLatencyFrames(); }
        // One value of a bus insert slot (M16, docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 9): id 0 kind (registry id of an Insert kind, 0 empties the slot), 1 on (0/1),
        // 2 Mix percent, 16 + n the kind's parameter n (KindSpec::params). False for an inactive bus, an empty slot, an unknown id or a non-finite value.
        // Control rate; a kind change allocates (never from the audio callback).
        bool setBusInsert(size_t _bus, size_t _slot, uint32_t _id, float _value) { return setNodeInsert(false, _bus, _slot, _id, _value); }
        // The same for a track (M22: up to mix::maxTrackInserts slots after the channel strip) when `_track` is true; `_index` is then the track.
        bool setNodeInsert(bool _track, size_t _index, size_t _slot, uint32_t _id, float _value)
        {
            if(!std::isfinite(_value)) return false;
            if(_track && chainEditDeferred(_index, _slot, _id, _value)) return true;   // modular chain C1: an edit of a playing track waits for the bottom of the 10 ms dip
            return applyNodeInsert(_track, _index, _slot, _id, _value);
        }
        // The same for the effect nodes of layer 2..4 (`_layer` 1..3) of a Layers track (docs/MULTI.md, MODULAR-CHAIN.md 11b): the layer lane's own list. A kind change of a playing
        // track waits for the bottom of the track's 10 ms dip, as a track node's does.
        bool setLayerInsert(size_t _track, size_t _layer, size_t _slot, uint32_t _id, float _value)
        {
            if(_track >= m_trackCount || _layer < 1 || _layer >= maxLayers || _slot >= mix::maxTrackInserts || !std::isfinite(_value)) return false;
            if(chainEditDeferred(_track, _slot, _id, _value, uint8_t(_layer))) return true;
            return applyLayerInsert(_track, _layer, _slot, _id, _value);
        }
        bool applyLayerInsert(size_t _track, size_t _layer, size_t _slot, uint32_t _id, float _value)
        {
            auto& g = m_mixGraph;
            switch(_id)
            {
            case 0:
            {
                const bool ok = _value >= 0.0f && _value <= 65535.0f && g.setLaneInsertKind(_track, _layer, _slot, uint16_t(_value));
                if(ok) laneNodeKindSet(_track, _layer, _slot, uint16_t(_value));
                return ok;
            }
            case 1: return g.setLaneInsertOn(_track, _layer, _slot, _value != 0.0f);
            case 2: return g.setLaneInsertMix(_track, _layer, _slot, std::clamp(_value, 0.0f, 100.0f));
            default:
            {
                const bool ok = _id >= 16 && _id < 16 + 256 && g.setLaneInsertParam(_track, _layer, _slot, uint16_t(_id - 16), _value);
                if(ok) laneNodeParamSet(_track, _layer, _slot, uint16_t(_id - 16), _value);
                return ok;
            }
            }
        }
        [[nodiscard]] uint16_t layerInsertKind(size_t _track, size_t _layer, size_t _slot) const
        { return _track < m_trackCount && _layer >= 1 && _layer < maxLayers ? m_mixGraph.trackInsertKind(m_mixGraph.laneIndex(_track, _layer), _slot) : uint16_t(0); }
        bool applyNodeInsert(bool _track, size_t _index, size_t _slot, uint32_t _id, float _value)
        {
            auto& g = m_mixGraph;
            switch(_id)
            {
            case 0:
            {
                if(!(_value >= 0.0f && _value <= 65535.0f)) return false;
                const bool ok = _track ? _index < m_trackCount && g.setTrackInsertKind(_index, _slot, uint16_t(_value)) : g.setInsertKind(_index, _slot, uint16_t(_value));
                if(ok && _track) nodeKindSet(_index, _slot, uint16_t(_value));
                return ok;
            }
            case 1: return _track ? _index < m_trackCount && g.setTrackInsertOn(_index, _slot, _value != 0.0f) : g.setInsertOn(_index, _slot, _value != 0.0f);
            case 2:
            {
                const float mixPercent = std::clamp(_value, 0.0f, 100.0f);
                return _track ? _index < m_trackCount && g.setTrackInsertMix(_index, _slot, mixPercent) : g.setInsertMix(_index, _slot, mixPercent);
            }
            default:
                if(_id < 16 || _id >= 16 + 256) return false;
            {
                const bool ok = _track ? _index < m_trackCount && g.setTrackInsertParam(_index, _slot, uint16_t(_id - 16), _value) : g.setInsertParam(_index, _slot, uint16_t(_id - 16), _value);
                if(ok && _track) nodeParamSet(_index, _slot, uint16_t(_id - 16), _value);
                return ok;
            }
            }
        }
        [[nodiscard]] uint16_t trackInsertKind(size_t _track, size_t _slot) const { return m_mixGraph.trackInsertKind(_track, _slot); }
        [[nodiscard]] uint16_t busInsertKind(size_t _bus, size_t _slot) const { return m_mixGraph.insertKind(_bus, _slot); }
        // The channel strip of a track (M15): one value per call, ids are mix::StripId; clamped to the row. False for an unknown track or id or a
        // non-finite value. Control rate, no allocation.
        bool setStrip(size_t _track, uint32_t _id, float _value)
        {
            // a Distance / Height a trig has locked keeps the lock's value until the next trig; the project's new value is what comes back then
            if(_track < m_trackCount && (_id == mix::stripDistance || _id == mix::stripHeight) && ((m_stripLocked[_track] >> (_id == mix::stripHeight ? 1 : 0)) & 1u) != 0)
            {
                if(!std::isfinite(_value)) return false;
                m_stripSaved[_track][_id == mix::stripHeight ? 1 : 0] = _value;
                return true;
            }
            return applyStrip(_track, _id, _value);
        }
        // The strip lock of a trig (LockParameter::StripDistanceLock / StripHeightLock): `grid` 0..127 as the project stores it. Control rate, no allocation.
        void stripLock(size_t _track, unsigned _which, float _grid)
        {
            if(_track >= m_trackCount || _which > 1 || !std::isfinite(_grid)) return;
            const float g = std::clamp(std::round(_grid), 0.0f, 127.0f);
            const uint32_t id = _which == 0 ? mix::stripDistance : mix::stripHeight;
            const float real = _which == 0 ? g * 100.0f / 127.0f : g == 64.0f ? 0.0f : g < 64.0f ? (g - 64.0f) * 100.0f / 64.0f : (g - 64.0f) * 100.0f / 63.0f;
            if(((m_stripLocked[_track] >> _which) & 1u) == 0) m_stripSaved[_track][_which] = m_strips[_track].value(id);
            m_stripLocked[_track] = uint8_t(m_stripLocked[_track] | (1u << _which));
            applyStrip(_track, id, real);
        }
        void stripUnlockAll(size_t _track)
        {
            if(_track >= m_trackCount || m_stripLocked[_track] == 0) return;
            const uint8_t bits = m_stripLocked[_track];
            m_stripLocked[_track] = 0;
            if(bits & 1u) applyStrip(_track, mix::stripDistance, m_stripSaved[_track][0]);
            if(bits & 2u) applyStrip(_track, mix::stripHeight, m_stripSaved[_track][1]);
        }
        bool applyStrip(size_t _track, uint32_t _id, float _value)
        {
            if(_track >= m_trackCount || !m_strips[_track].set(_id, _value, smoothingFrames())) return false;
            m_stripsR[_track].set(_id, _value, smoothingFrames());   // the right channel's strip of a stereo insert chain: the same settings
            if(_id == mix::stripDistance)   // spatial depth: the level drop and the extra reverb send ride the track's graph edges, gliding like the air filter
            {
                const float d = m_strips[_track].value(mix::stripDistance) * 0.01f;
                m_mixGraph.setTrackSpace(_track, mix::space::levelGain(d), mix::space::sendFactor(d), uint32_t(mix::space::smoothSeconds * float(m_sampleRate)));
            }
            return true;
        }
        [[nodiscard]] float stripValue(size_t _track, uint32_t _id) const { return _track < m_trackCount ? m_strips[_track].value(_id) : 0.0f; }
        [[nodiscard]] const mix::ChannelStrip& strip(size_t _track) const { return m_strips[_track]; }   // read-only (the response picture copies it off the audio thread)
        [[nodiscard]] cost::Meter& cost() { return m_cost; }   // what takes the load (fnaCost.h): the session begins and ends its blocks, the sites below charge it
        [[nodiscard]] const cost::Meter& cost() const { return m_cost; }
        [[nodiscard]] MixGraph& mixGraph() { return m_mixGraph; }
        [[nodiscard]] const MixGraph& mixGraph() const { return m_mixGraph; }
        [[nodiscard]] float busPeak(size_t _bus) const { return m_mixGraph.busPeak(_bus); }
        [[nodiscard]] float busRms(size_t _bus) const { return std::sqrt(m_mixGraph.busSumSquares(_bus) * (1.0f / liveBlock)); }
        [[nodiscard]] const float* busPair(size_t _pair, size_t _channel) const { return m_mixGraph.pairChannel(_pair, _channel); }
        // Non-finite samples (NaN, Inf) the live route replaced by silence (review C2): per track at the mixer input and Punch input, and
        // after the mixer. Written by the audio thread, readable from any thread.
        [[nodiscard]] uint32_t nonFiniteCount(size_t _track) const { return _track < maxTrackCount ? m_nonFinite[_track].get() : 0u; }
        [[nodiscard]] uint32_t nonFiniteMixCount() const { return m_nonFiniteMix.get(); }
        [[nodiscard]] uint32_t nonFiniteTotal() const;
        // Maps nominal integer PTCH/DEC/RAMP/RDEC and selects raw source mode on
        // an existing GND track at44100 Hz. Rejects without changing the track.
        bool setGndRawKnobs(size_t track, const std::array<double,4>& knobs);
        // TRX-BD: the eight positional knobs PTCH DEC RAMP RDEC STRT NOIS HARM CLIP (integers 0..127).
        bool setTrxBdKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-SD: the eight positional knobs PTCH DEC BUMP BENV SNAP TONE TUNE CLIP (integers 0..127).
        bool setTrxSdKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-XT: the seven positional knobs PTCH DEC RAMP RDEC DAMP DIST DTYP (integers 0..127).
        bool setTrxXtKnobs(size_t track, const std::array<double,7>& knobs);
        // TRX-XC: the same seven positional knobs (integers 0..127).
        bool setTrxXcKnobs(size_t track, const std::array<double,7>& knobs);
        // TRX-RS: the three positional knobs PTCH DEC DIST (integers 0..127).
        bool setTrxRsKnobs(size_t track, const std::array<double,3>& knobs);
        // TRX-B2: the eight positional knobs PTCH DEC RAMP HOLD TICK NOIS DIRT DIST (integers 0..127). The HOLD law follows
        // the table source (setTableSource).
        bool setTrxB2Knobs(size_t track, const std::array<double,8>& knobs);
        // EFM machines: the eight positional knobs of the track's EFM machine (integers 0..127, see EfmLaws::knobCount;
        // CB and CY have seven, their eighth value is ignored). Refused when the track runs another machine.
        bool setEfmKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CH: the 5 positional knobs GAP DEC HPF LPF MTAL (integers 0..127).
        bool setTrxChKnobs(size_t track, const std::array<double,5>& knobs);
        // TRX-OH: the 5 positional knobs GAP DEC HPF LPF MTAL (integers 0..127).
        bool setTrxOhKnobs(size_t track, const std::array<double,5>& knobs);
        // TRX-CP: the 8 positional knobs CLPY TONE HARD RICH RATE ROOM RSIZ RTUN (integers 0..127).
        bool setTrxCpKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CB: the 6 positional knobs PTCH DEC ENH DAMP TONE BUMP (integers 0..127).
        bool setTrxCbKnobs(size_t track, const std::array<double,6>& knobs);
        // P-I-MA: the five positional knobs GRNS DEC GLEN SIZE HARD (integers 0..127). The CPU writer's tables follow the
        // table source (setTableSource).
        bool setPiMaKnobs(size_t track, const std::array<double,5>& knobs);
        // ---- sample player and RAM recorder (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)) ----
        // Player knobs PTCH DEC HOLD BRR STRT END RTRG RTIM (integers 0..127); recorder knobs MLEV MBAL ILEV IBAL CUE1 CUE2 LEN RATE.
        bool setMdSampleKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMdRecorderKnobs(size_t track, const std::array<double,8>& knobs);
        // What the player plays (0 none, 1..sampleSlots a user slot, MdSampleBank::ramFlag + j a RAM buffer) and where the recorder records.
        bool setMdSampleSource(size_t track, uint32_t source);
        bool setMdRecordBuffer(size_t track, uint32_t buffer, int64_t capacityCodes);
        // FNA extension: START / END in sample frames (-1 = the knob law) and the record length in frames (-1 = the LEN knob).
        bool setMdSampleFine(size_t track, int64_t startFrame, int64_t endFrame);
        bool setMdRecordFrames(size_t track, int64_t frames);
        // The sample memory: the bank and its limits. Changes only outside the render callback.
        // The source a sample-player track played at its last trig (a Sample modulator may shift it from the track own); 0 = none yet.
        uint32_t playedSource(size_t track) const { return track < m_trackCount ? m_playedSource[track] : 0; }
        // The phase of a running MSEG for the editor's phase line (snapshot modPhase): `k` 0..2 = Mod 2..4 of the track (an MM-chain track has Mod 4 only, k = 2). 0 = none running,
        // else 0x10000 | (position on the timeline / its last point) * 65535. Audio thread (the snapshot writer); a type test per slot, the timeline is built only for a running MSEG.
        uint32_t modPhaseWord(size_t track, unsigned k) const;
        // The first live Chaos slot of the project, any track (snapshot `chaos`, docs/MODULAR-CHAIN.md section 10): the system, A's raw coordinates, the speed knob / 127 and the system's constants as tuned.
        // on = false (the rest zero) when no Chaos slot with a target runs. Reads state only; allocation-free.
        struct ChaosView { bool on = false; int system = 0; double xyz[3] = {0, 0, 0}; double speed = 0; double params[3] = {0, 0, 0}; };
        ChaosView chaosView() const;
        // The first CIRCUIT track of the project (snapshot `circuit`, docs/machines/circuit.md): its board 0..5 (Tank Ladder Res Relax Clip Bridge), the note (60 = C4), the excitation 0..3
        // (Step Pulse Train Noise) from the track's knobs, and the trace of its last voice block: 3 nodes x 32 raw volts, node-major (nodes[k * 32 + i]); nullptr while the voice is silent.
        // on = false when no track runs a CIRCUIT. Reads state only; allocation-free.
        struct CircuitView { bool on = false; int board = 0; int note = 60; int exc = 0; int row = 0; uint32_t misses = 0, resets = 0; const float* nodes = nullptr; };
        CircuitView circuitView() const;
        MdSampleSystem& mdSample() { return m_mdSample; }
        [[nodiscard]] const MdSampleSystem& mdSample() const { return m_mdSample; }
        // TRX-CY: the 6 positional knobs RICH DEC TOP TTUN SIZE PEAK (integers 0..127).
        bool setTrxCyKnobs(size_t track, const std::array<double,6>& knobs);
        // TRX-MA: the 8 positional knobs ATT SUS REV DAMP RATL RTYP TONE HARD (integers 0..127).
        bool setTrxMaKnobs(size_t track, const std::array<double,8>& knobs);
        // TRX-CL: the 6 positional knobs PTCH DEC DUAL ENH TUNE CLIC (integers 0..127).
        bool setTrxClKnobs(size_t track, const std::array<double,6>& knobs);
        bool setMiVaKnobs(size_t track, const std::array<double,8>& knobs);
        bool setMiSynthKnobs(size_t track, const std::array<double,8>& knobs);   // the Plaits synth machines, by the track's machine
        bool setMiPercKnobs(size_t track, const std::array<double,8>& knobs);   // MI-NOIS .. MI-HH (141..147): PTCH DEC HARM TIMB MORP ATT|ALT FINE LVL
        bool setPhysKnobs(size_t track, const std::array<double,8>& knobs);   // Rings / Elements machines (150..155): the eight knobs of the track's machine page
        bool setCircuitKnobs(size_t track, const std::array<double,8>& knobs);   // CIRCUIT (113): BORD PTCH DAMP DRIV EXC CUT BITE LVL
        bool setFaustKnobs(size_t track, const std::array<double,8>& knobs);   // every Faust machine (112, 115..125), by the track machine: its knobs in lock-slot order (fnaFaustTable.h)
        bool setVa2Knobs(size_t track, const std::array<double,8>& knobs);       // VA-2 (192): PTCH WAVE DETN CUT RES ENV DEC DRIV
        bool setChaosKnobs(size_t track, const std::array<double,8>& knobs);      // CHAOS (127): SYS PTCH CHAR AXIS DRFT SUB NOIS LVL
        bool setPartialsKnobs(size_t track, const std::array<double,8>& knobs);  // PARTIALS (114): PTCH SHAP STR CUT RES FORM COMB DCY
        // MULTI (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25))): the 8 positional knobs PTCH DEC STRT VEL RR LOOP REL LVL (integers 0..127), and the plan of the track's instrument.
        // The plan is owned by the caller (Session); the engine only reads it from the audio side. Message thread, between renders. nullptr clears it.
        bool setMultiKnobs(size_t track, const std::array<double,8>& knobs);
        // WAVE (machine 109): the 8 positional knobs PTCH DEC SCAN SENV ATK VEL FINE LVL. The track's instrument plan (the same pointer as MULTI's) holds the table.
        bool setWaveKnobs(size_t track, const std::array<double,8>& knobs);
        // GR-SMP / GR-WAVE (machines 160, 161): the 8 positional knobs POSN SIZE DENS PTCH SPRD TEXT DEC LVL. The track's instrument plan (a sample zone or a wavetable) is the grain source.
        bool setGranularKnobs(size_t track, const std::array<double,8>& knobs);
        void setStreams(stream::Streams* streams) { m_streams = streams; }
        // Offline renders: a streamed MD run that is not resident calls this until the disk has delivered (never set for live audio).
        void setStreamOfflineWait(void (*wait)(void*), void* context) { m_streamWait = wait; m_streamWaitContext = context; }   // streamed MULTI zones lease from it (null: they are silent)
        void setMultiPlan(size_t track, MultiPlan* plan) { if(track < maxTrackCount) m_multiPlans[track] = plan; }
        [[nodiscard]] MultiPlan* multiPlan(size_t track) const { return track < maxTrackCount ? m_multiPlans[track] : nullptr; }
        // The round robin of every plan starts again (the sequencer's Start).
        void resetMultiRoundRobin() { for(auto* p : m_multiPlans) if(p) p->resetRoundRobin(); }
        // True while a voice (a track voice or a pool voice) still plays a zone of `plan`: the owner deletes a replaced plan only when this is false. Message thread; the read is racy
        // but only ever errs towards "in use" for a frame, and a plan that is no longer any track's plan is never picked again.
        [[nodiscard]] bool multiPlanInUse(const MultiPlan* plan) const
        {
            const auto reads = [plan](const SourceVoice& v) { return (v.holds(MachineType::MdMultiCandidate) && v.mdMulti().reads(plan)) || (v.holds(MachineType::MdWaveCandidate) && v.mdWave().reads(plan)) || (v.holds(MachineType::MdGrSmpCandidate) && v.mdGranular().source().reads(plan)); };
            for(const auto& v : m_voices) if(reads(v)) return true;
            for(const auto& v : m_pool) if(reads(v.source)) return true;
            return false;
        }
        // The Monomachine machines (ABI ids 64..77): the 8 positional knobs, integers 0..127 (the eighth is TUNE), docs/MACHINES.md (Monomachine machines on the MM tracks).
        bool setMmKnobs(size_t track, const std::array<double,8>& knobs);
        // Monomachine page controls (docs/MACHINES.md (MM CPU side of the track chain (review record))): group 0 AMP, 1 FLT, 2 EFX (eight knobs 0..127 each); lfo 0..2 = PAGE DEST TRIG WAVE MULT SPD INTL DEPTH (indices and knobs).
        bool setMmPage(size_t track, size_t group, const std::array<double,8>& knobs);
        bool setMmLfo(size_t track, size_t lfo, const std::array<double,8>& values);
        // The multi envelope ATK DEC SUS REL (knobs 0..127).
        bool setMmMulti(size_t track, const std::array<double,4>& knobs);
        // Off: a note's velocity reaches only what the kit's ASSIGN page gives it, as on a Monomachine, and not the level (mdmm). Before the first note.
        void setVelocityToLevel(const bool on) { m_velocityToLevel = on; }
        void setMmDproWave(uint32_t wave, const int32_t* words) { m_mmTables.setDproWave(wave, words); }   // a wave of the player's own (MmSharedTables::setDproWave)
        bool setMmJoystick(size_t track, const std::array<uint8_t, 4>& position);   // right, left, up, down: the first sources of the ASSIGN slots
        bool setMmPortMode(size_t track, int mode);   // PORTAMENTO 0 ALWAYS, 1 ONLY LEGATO
        // The routing of a Monomachine track (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): the output buses it adds to (bit 0 AB, 1 CD, 2 EF) and, for an FX machine, its input
        // (0 NEIGHBOR, 1 INP A, 2 INP B, 3 INP A+B, 4 BUS AB, 5 BUS CD, 6 BUS EF, 7 none).
        bool setMmRouting(size_t track, int outputs, int input);
        bool m_mmLegatoHint = false;
        bool m_patternWindow = false;   // the first step of the sequencer's pattern is running (between the pattern-start Tick and the next step's Tick): an MM trig in it carries the pattern start to its Mod 4
        uint8_t m_mmTrigMask = 7;   // the envelopes the trigger being applied fires (arpeggiator notes)
        // TRX-S2: the 8 positional knobs PTCH DEC NOIS NDEC POWR TUNE NTUN NTYP (integers 0..127).
        bool setTrxS2Knobs(size_t track, const std::array<double,8>& knobs);
        // E12-BD: the 8 positional knobs PTCH DEC SNAP SPLN STRT RTRG RTIM BEND (integers 0..127).
        bool setE12BdKnobs(size_t track, const std::array<double,8>& knobs);
        // The single-sample E12 machines (HT LT CP ...): the 8 positional knobs PTCH DEC HP HPQ STRT RTRG RTIM BEND (integers 0..127). Refused when the
        // track runs another machine than `kind`.
        bool setE12SingleKnobs(size_t track, E12Kind kind, const std::array<double,8>& knobs);
        // The pair E12 machines (SD RS RC ...): the 8 positional knobs PTCH DEC HP (RING | RATL | BELL | REAL | SLEW | BC) STRT RTRG RTIM BEND (integers 0..127); E12-RS's level law
        // follows the table source (setTableSource). Refused when the track runs another machine than `kind`.
        bool setE12PairKnobs(size_t track, E12Kind kind, const std::array<double,8>& knobs);
        // P-I-BD: the six positional knobs PTCH DEC HARD HAMR TENS DAMP (integers 0..127). The HAMR and DAMP laws follow the
        // table source (setTableSource). Refused when the track runs another machine.
        bool setPiBdKnobs(size_t track, const std::array<double,6>& knobs);
        // P-I-MT .. P-I-RS: the positional knobs (integers 0..127) of the track's machine, in the order of the CPU writer
        // words (the first parameterCount entries are used: ML 4, the others 8). Refused when the track runs another machine.
        bool setPiKnobs(size_t track, const std::array<double,8>& knobs);
        // INP machines: the positional knobs of the track's routine (G five, F and E eight; integers 0..127, the entries past the
        // routine's count are ignored). The CPU writer's decay tables follow the table source. Refused for another machine.
        bool setInpKnobs(size_t track, const std::array<double,8>& knobs);
        // Host audio input (docs/DSP-MD.md (INP external-input machines (INP-GA, GB, FA, FB, EA, EB) machine review)): the next `frames` engine frames receive these input frames (planar, 44,100 Hz, the
        // engine's own rate; the host rate conversion belongs to Session). A null right channel repeats the left one; null
        // pointers mean silence. The buffers must stay valid until the render call that consumes them returns; frames beyond
        // the supplied count are silent. Real-time safe.
        void setInput(const float* left, const float* right, size_t frames);
        // Selects the TRX-SD data tables (original ROM words or FNA's replacements, fnaTrxSdTables.h). The CLIP
        // control law of the engine's own lock path follows the selection; knobs a host already converted keep
        // the compile-time default (FNA_TRX_SD_FNA_TABLES). Real-time safe; takes effect from the next block.
        void setTrxSdTableSource(TrxSdTables::Source source) { m_trxSdSource = source; }
        [[nodiscard]] TrxSdTables::Source trxSdTableSource() const { return m_trxSdSource; }
        // Research seam: replaces FNA's transient windows (288 words each, borrowed, null restores the
        // product windows). Used by the private replay to feed other windows; never set by a host.
        void setTrxBdTransientOverride(const int32_t* t1, const int32_t* t2) { m_trxOverrideT1 = t1; m_trxOverrideT2 = t2; }
        // Which data the table-driven stages read (docs/ROM-TABLES.md): the original machine tables (the
        // default; engine/romTables/, builds containing them are not releasable) or FNA's own approximations
        // (TRX-BD windows, TRX-SD tables, EQ and drive knob laws). One switch for all of them; setTrxSdTableSource
        // remains for a TRX-SD-only override (the next setTableSource overwrites it). Survives prepare() and resetProject(); a change takes
        // effect at the next block (live EQ/drive words are recomputed). No allocation, safe between blocks.
        void setTableSource(TableSource source);
        [[nodiscard]] TableSource tableSource() const { return m_tableSource; }
        // The notice that marks a build as holding original-machine tables (provenance check marker).
        static const char* romTablesNotice();
        // Real-time safe: restores the freshly prepared state (see fnaEngine.cpp). Requires a prior prepare().
        // Returns false (no change) when prepare() has not succeeded.
        bool resetProject();
        // Export start (2026-11-02): every piece of render state back to the freshly prepared one, the project (tracks, mixer, samples, plans) kept. Frame 0, no voices, rest counters, LFOs, noise
        // seeds (a voice re-initialises at its first trigger), delay / reverb tails, strip and insert memory: the same project then exports to the same bytes. The mixer graph as configured (buses, returns,
        // routes, sends, inserts, strips) stays (MixGraph::clearTails, RC 2026-11-02 export-graph). Control thread, between blocks.
        void resetForExport();
        [[nodiscard]] const TrackParameters& trackParameters(size_t _track) const;

        // Explicit offline shared-track experiment (the recovered 32-frame track block), separate from the live block
        // route. Configure before each changed block. Controls are nominal experiment knobs, applied immediately.
        // prepare() clears this state. Ordinary source triggers/locks do not touch it.
        bool configureMdTrackBlockForAnalysis(size_t track, const MdTrackBlockCandidate::Controls& controls);
        // Optional raw-coefficient EQ for the configured block experiment only.
        // Its coefficients include the original stage gain; no extra /8 is applied.
        // configureMdTrackBlockForAnalysis retains it; prepare() clears it.
        bool configureMdTrackRawEqForAnalysis(size_t track, const TrackEqAudioCandidate::Coefficients& coefficients);
        // Same raw EQ route, with coefficients generated from four caller-supplied
        // PCM24 control scalars (TrackEqControlCandidate). Rejects (state untouched)
        // on out-of-domain scalars or a non-positive denominator. No knob mapping.
        bool configureMdTrackRawEqFromScalarsForAnalysis(size_t track, const TrackEqControlCandidate::Scalars& scalars);
        // Same raw EQ route, coefficients from FNA's own knob law (TrackEqOffsetLaw; TrackEqKnobLaw is the earlier simple law,
        // docs/SEQUENCER.md (FNA knob laws: EQ and drive)): an original design approximating the MD feel, NOT
        // MD-exact. eqf/eqg are nominal knobs 0..127; out-of-range rejects untouched.
        bool configureMdTrackEqFromKnobsForAnalysis(size_t track, int eqf, int eqg);
        // Optional recovered drive/DC with caller-supplied raw gains. Plan and
        // nominal edits preserve raw history/mode; prepare clears both. Analysis only.
        bool configureMdTrackRawDriveForAnalysis(size_t track, const TrackDriveAudioCandidate::Plan& plan);
        // Same raw drive route, gains from FNA's own DIST knob law (TrackDriveKnobLaw,
        // NOT MD-exact). dist is the nominal knob 0..127.
        bool configureMdTrackDriveFromKnobForAnalysis(size_t track, int dist);
        // Recovered AM uses this Engine's prepared shared waveform. Explicit
        // analysis selection only; knob edits retain it and prepare() clears it.
        bool enableMdTrackGeneratedAmForAnalysis(size_t track);
        // Exactly 32 planar frames; consumes a complete block without buffering or
        // advancing the Engine event clock. Filter's intrinsic delay remains inside
        // the block result. Exact in-place buffers supported; partial overlap is not.
        // Invalid track, unconfigured processor, pointers or input reject atomically.
        bool processMdTrackBlockForAnalysis(size_t track, const float* inputLeft, const float* inputRight,
                                           float* outputLeft, float* outputRight);
        // Dry source observation using the actual GND renderer and event scheduler.
        // Dedicated prepared instance only: advances its absolute frame clock, but
        // does not process shared track, mixer, effects or master state. All non-
        // global events must target this track; reject invalid arguments atomically.
        bool processGndSourceForAnalysis(size_t _track, float* _output, size_t _frames,
                                         const Event* _events = nullptr, size_t _eventCount = 0);
        // ---- Live recovered block route (the only render path; see docs/STATUS.md (Now)) ----
        // Enabling clears all live state; prepare() disables it. Every track that has been given parameters is then block-routed:
        // source -> MdTrackBlockCandidate (generated AM, EQ, recovered filter pair, SRR, drive) in 32-frame blocks ->
        // generated-wave mixer. Controls travel through MdControlClock. The clock is a deterministic model of measured
        // cadences, not MD-exact. Analysis block calls are refused here.
        bool setLiveBlockMode(bool enabled);
        [[nodiscard]] bool liveBlockMode() const { return m_liveMode; }
        // Linked-kit loads seen so far (a KitLoad event reached the engine) and the kit of the last one: the host reads them to apply the
        // kit's knob values (the engine only resets the LFOs). Never reset by a project reset: the host compares counts.
        [[nodiscard]] uint32_t kitLoadCount() const { return m_kitLoadCount; }
        [[nodiscard]] int32_t lastKitLoad() const { return m_lastKitLoad; }
        [[nodiscard]] bool liveBlockRouted(size_t track) const { return track < m_trackCount && m_liveBlockTrack[track]; }
        // Internal frame at which setters called between blocks take effect on the control
        // clock (host horizon converted by Session). Never behind the engine frame.
        void setLiveEditFrame(uint64_t frame) { m_liveEditFrame = frame; }
        // Live LFO tempo scalar source: BPM, stamped like an edit (internal frame, applied at the first block
        // start at or after it). T = round(BPM * 24).
        void setLiveTempo(double bpm);
        // Pattern load / transport start: one extra no-clock control pass at the next 96-frame slot.
        void liveTransportStart();
        // ---- MID and CTR machines (docs/DSP-MD.md (MID and CTR machines (review record))) ----
        // A track that is a MID-01..16 machine sends MIDI (its channel is the machine's number); a track that is a CTR machine writes other
        // tracks' parameters or a master effect. Neither makes a sound: give the track the silent GND-EMPTY machine as well. The role keeps the
        // 24 kit words of the track (NOTE .. LFOM, or P1..P8 and the rest) in the control machine; the track's sequencer trigs, locks and
        // live knobs reach it as the engine's usual events. Role None releases the track (a sounding note is switched off).
        enum class ControlRole : uint8_t { None, Midi, CtrAll, Ctr8p, CtrEcho, CtrGate, CtrEq, CtrDynamix };
        bool setControlRole(size_t track, ControlRole role, unsigned midiChannel = 0);
        [[nodiscard]] ControlRole controlRole(size_t track) const { return track < m_trackCount ? m_controlRole[track] : ControlRole::None; }
        // The kit value of one word (0..127), quiet (nothing is sent or written): the knob at rest, a project load.
        void setControlParam(size_t track, unsigned parameter, unsigned value);
        // A live knob turn at the live edit frame: a MID machine sends the value, a CTR machine writes its targets.
        void editControlParam(size_t track, unsigned parameter, unsigned value);
        // The parameters with a lock somewhere in the pattern (bit p = word p): a CTR machine writes their kit values when the sequence starts.
        void setControlLockRows(size_t track, uint32_t rows) { if(track < m_trackCount) m_controlLockRows[track] = rows; }
        // The kit word of any track as the engine holds it (0..127); 0 for a word the machine does not keep.
        [[nodiscard]] unsigned kitWord(size_t track, unsigned parameter) const;
        // The MIDI the MID machines send, frame-sorted (internal frames). The host takes what is due and calls consumeMidiOut.
        [[nodiscard]] const MidiOutQueue& midiOut() const { return m_midiOut; }
        void consumeMidiOut(size_t count) { m_midiOut.consume(count); }
        // Per-track MIDI out (2026-10-30): a track with a channel (0..15; -1 = off, the default) reports its note on / off into the same queue, tagged with the track. Zero cost while no track is on.
        // A trig is a note on (the step's note, else C4) at the trig's frame, a NoteOff event or the next trig ends it; a track that is not a Monomachine one also ends it after midiOutGateFrames.
        static constexpr uint64_t midiOutGateFrames = 5512;
        void setTrackMidiOut(size_t track, int channel);
        // Ends the notes the tracks hold on their MIDI out channels now (a transport stop).
        void releaseTrackMidiOut();
        // Writes of CTR-RE/GB/EQ/DX since the last call: (master effect 0 Gate Box, 1 Rhythm Echo, 2 EQ, 3 Dynamix; knob 0..7; value; internal frame).
        // The session applies them to the returns panel like a knob turn.
        struct FxWrite { uint64_t frame; uint8_t fx, param, value; };
        [[nodiscard]] size_t fxWriteCount() const { return m_fxWriteCount; }
        [[nodiscard]] const FxWrite& fxWrite(size_t i) const { return m_fxWrites[i]; }
        void clearFxWrites() { m_fxWriteCount = 0; }
        [[nodiscard]] const MdControlClock& liveClock() const { return m_liveClock; }
        // The machine parameters (bit i = parameter i of kit parameters 0..7) the live LFO currently replaces with the machine
        // writer's words, and those words (research and tests; GND-SIN uses its raw path and reports 0).
        // The parameters the voice of a track renders with (the runtime parameters, locks and the live LFO's machine words applied).
        // The word a Monomachine track's control clock publishes for smoothed word `index` (AMP, FLT, EFX 0..23, SYN 24..31); 0 on any other machine. Tests.
        // The 16-frame chain blocks the track's Monomachine control has run (its time; fnaMmControl.h): it runs on while the voice is silent or the track rests (TASKS 17).
        [[nodiscard]] uint32_t mmControlBlocks(size_t track) const { return track < m_trackCount && m_voices[track].holdsMm() ? m_voices[track].mdMm().control().block() : 0; }
        [[nodiscard]] int32_t mmControlWord(size_t track, int index) const { return track < m_trackCount && isMmMachine(m_runtimeTracks[track].machine) && m_voices[track].holdsMm() && index >= 0 && index < mmcpu::smoothedWords ? m_voices[track].mdMm().control().word(index) : 0; }
        // Free-node modulation (C4, tests): the words of a track the engine currently plays from a live target (bit = 8 * slot + knob), the last effective word it played, the base value the project sent.
        [[nodiscard]] uint64_t nodeOwnedMask(size_t track) const { return track < m_trackCount ? m_nodeOwned[track] : 0; }
        [[nodiscard]] uint64_t nodeLockedMask(size_t track) const { return track < m_trackCount ? m_nodeLocked[track] : 0; }   // 11d: the node-knob locks of the trig being played
        [[nodiscard]] uint16_t nodeLastWord(size_t track, unsigned word) const { return track < m_trackCount && word < nodemod::wordCount ? m_nodeLast[track][word] : 0; }
        [[nodiscard]] float nodeBaseValue(size_t track, unsigned word) const { return track < m_trackCount && word < nodemod::wordCount ? m_nodeBase[track][word] : 0.0f; }
        [[nodiscard]] const TrackParameters& runtimeTrackParameters(size_t track) const { return m_runtimeTracks[track < m_trackCount ? track : 0]; }
        [[nodiscard]] const TrackParameters& smoothedTrackParameters(size_t track) const { return m_smoothedTracks[track < m_trackCount ? track : 0]; }
        // Applies one 14-bit effective word to machine parameter `index` (0..7) of `parameters` through the machine's CPU writer law: what
        // the live LFO does every block, and a raw lock with 128 * knob. False for a parameter the machine does not have (inert) or a
        // machine without positional words (GND-SIN, GND-EMPTY, the legacy machines). Research and tests.
        bool applyMachineWord(TrackParameters& parameters, size_t index, uint32_t word);
        [[nodiscard]] std::array<uint16_t, 4> liveMixerWords(size_t track) const { return track < m_trackCount ? m_liveMixerWords[track] : std::array<uint16_t, 4>{}; }   // VOL PAN DEL REV words the mixer last took from the writer plane (tests)
        [[nodiscard]] uint32_t liveEditMask(size_t track) const { return track < m_trackCount ? m_liveEditMask[track] : 0u; }   // words on the knob-edit writer path (tests)
        [[nodiscard]] uint8_t liveMachineMask(size_t track) const { return track < m_trackCount ? m_liveMachineMask[track] : uint8_t(0); }
        [[nodiscard]] uint16_t liveMachineWord(size_t track, size_t index) const { return track < m_trackCount && index < 8 ? m_liveMachineWords[track][index] : uint16_t(0); }
        [[nodiscard]] uint64_t frame() const { return m_frame; }
        // Exactly 32 frames starting at a 32-aligned engine frame. Events (sorted, absolute
        // internal frames) are applied at their frame; control words are read at block start.
        // Same six-bus output as renderMixerForAnalysis. No allocation, locks or I/O.
        bool renderLiveBlock(const std::array<float*, MixerCandidate::BusCount>& outputs,
                             const Event* events, size_t eventCount);
        // The two halves of renderLiveBlock (R2, docs/HOSTING.md (Project rate: the any-rate mixer (R0-R6))): renderTracks runs one internal block (events, voices, recovered chains,
        // extension effects) and leaves each track's handover signal (chain out x level gate, clamped) in trackSignal(t); mixBlock runs the float mix graph over one 32-frame block
        // of per-track inputs (one pointer per prepared track, 32 frames each; a project-rate Session feeds converted signals) into the six outputs.
        // renderLiveBlock = renderTracks + mixBlock(trackSignal) and is the same bits as before the split.
        bool renderTracks(const Event* events, size_t eventCount);
        // inputsRight (optional, one pointer per prepared track, null entries = mono): the right channel of a Layers track's handover pair (trackSignalRight, or its converted
        // copy at another project rate), so the layers' pans reach the strip at every rate.
        bool mixBlock(const float* const* inputs, const std::array<float*, MixerCandidate::BusCount>& outputs, const float* const* inputsRight = nullptr);
        [[nodiscard]] const float* trackSignal(const size_t track) const { return track < m_trackCount ? m_trackSignal[track].data() : nullptr; }
        // The right channel of the handover of a Layers track (same scaling as trackSignal), nullptr for any other track.
        [[nodiscard]] const float* trackSignalRight(const size_t track) const { return track < m_trackCount && m_trackStereoIn.test(track) ? m_trackSignalR[track].data() : nullptr; }
        // The rate the mix graph runs at (the project rate; 44.1 until a Session prepares another, R3). The voices and chains stay at internalRate.
        bool setProjectRate(const double rate)
        {
            if(rate != 44100.0 && rate != 48000.0 && rate != 88200.0 && rate != 96000.0) return false;
            if(rate == m_projectRate) return true;
            m_projectRate = rate; m_mixGraph.setRate(rate); return true;
        }
        [[nodiscard]] double projectRate() const { return m_projectRate; }
        [[nodiscard]] double sampleRate() const { return m_sampleRate; }
        // ---- Per-track taps (separate outputs, stems; live block route only) ----
        // A tapped track's dry stereo signal (after its chain, level and pan, before the returns and master) is written to liveTrackTap
        // for the 32 frames of each renderLiveBlock. A removed track (remove is a subset of tap) also leaves the mixer, so it is absent
        // from the six buses and from its delay/reverb/AUX sends: it is only on its own output. Bit n = track n.
        void setTrackTaps(const TrackMask& tap, TrackMask remove) { m_tapMask = tap; remove &= tap; m_tapRemove = remove; }
        [[nodiscard]] const TrackMask& trackTapMask() const { return m_tapMask; }
        [[nodiscard]] const TrackMask& trackTapRemoveMask() const { return m_tapRemove; }
        [[nodiscard]] const float* liveTrackTap(size_t track, size_t channel) const
        { return track < maxTrackCount && channel < 2 ? m_tapOut[track][channel].data() : nullptr; }
        // ---- Level tracks listening (2026-10-29, fnaTrackListen.h) ----
        // While on, mixBlock reads every track at its dry tap (the one the track meters read) and feeds the analysis; off costs nothing. The window is in
        // seconds of the project rate; state() turns Done by itself at its end. Control rate.
        void listenStart(const double seconds) { m_listen.start(m_projectRate, uint64_t(std::max(0.1, seconds) * m_projectRate)); }
        void listenStop() { m_listen.stop(); }
        [[nodiscard]] TrackListen::State listenState() const { return m_listen.state(); }
        const float* listenResults() { return m_listen.results(m_trackCount); }
        // ---- Print to slot (docs/ENGINE.md "Reverse and print") ----
        // While armed, renderLiveBlock appends what one source adds to the mix to two host-owned buffers (preallocated, `capacity` frames at the project rate):
        // kind 0 = a track at its dry tap (the one the meters read), 1 = a user bus, 2 = a return (its wet output; both after the node's fader). It stops by itself
        // when the buffers are full. No allocation; off costs one branch per block. Control rate, offline use only (Session::printNow).
        bool printArm(const uint32_t kind, const size_t index, float* left, float* right, const size_t capacity)
        {
            printDisarm();
            if(!left || !right || capacity == 0 || kind > 2) return false;
            if(kind == 0 && index >= m_trackCount) return false;
            if(kind == 1 && index >= m_mixGraph.busCapacity()) return false;
            if(kind == 2 && index >= m_mixGraph.returnCapacity()) return false;
            m_print = PrintTap{kind, index, left, right, capacity, 0, true};
            if(kind != 0) m_mixGraph.setPrintNode(int(kind == 1 ? index : m_mixGraph.returnNode(index)));
            return true;
        }
        void printDisarm() { m_print = PrintTap{}; m_mixGraph.setPrintNode(-1); }
        [[nodiscard]] size_t printFrames() const { return m_print.at; }
        [[nodiscard]] bool printFull() const { return m_print.armed && m_print.at >= m_print.capacity; }
        // ---- Track meters (E2) ----
        // Peak and RMS (linear, 1.0 = full scale) of a track's dry signal after its chain, level and pan, over the last renderLiveBlock
        // (32 frames). Written by the render, read by the same thread (Session publishes them to its lock-free meter bank).
        void liveTrackMeter(size_t track, float& peak, float& rms) const
        { peak = track < maxTrackCount ? m_meterPeak[track] : 0.0f; rms = track < maxTrackCount ? std::sqrt(m_meterSq[track] * (1.0f / liveBlock)) : 0.0f; }
        // MeterBank v2 input: the node's post-fader peak and sum of squares of the last block (true RMS needs the sum, not a per-block RMS).
        void liveTrackEnergy(size_t track, float& peak, float& sumSquares) const
        { peak = track < maxTrackCount ? m_meterPeak[track] : 0.0f; sumSquares = track < maxTrackCount ? m_meterSq[track] : 0.0f; }
        // Test seam (docs/DSP-MD.md (MD chain with a real machine source: review record (audit gap 2; gaps 6, 7, 9 in part))): the 32 frames the recovered track chain produced in the last renderLiveBlock for a
        // block-routed track (channel 0 or 1), before the track's level, pan and mixer gate. Null for an invalid track or channel.
        [[nodiscard]] const float* liveChainOut(size_t track, size_t channel) const
        { return track < m_trackCount && channel < 2 ? m_liveOut[track][channel].data() : nullptr; }
        // Notes waiting for their DSP block (test seam).
        [[nodiscard]] size_t pendingNoteCount() const { return m_pendingNoteCount; }
        [[nodiscard]] uint64_t pendingNoteFrame(size_t i) const { return i < m_pendingNoteCount ? m_pendingNotes[i].frame : 0; }
        // The block boundary at which a note on `track` raised at the engine's current frame (after the clock reached it) would start (research and tests).
        [[nodiscard]] uint64_t noteStartFrame(size_t track, uint32_t lead = 0) const { return noteLatchFrame(track, lead); }
        // The same for a sequencer trig raised at internal frame `frame`, also one that is still to come: the lattice repeats, so it is known beforehand.
        [[nodiscard]] uint64_t trigStartFrame(uint64_t frame, size_t track = 0) const { return noteLatchFrameAt(frame, track, MdControlClock::sequencerServiceLead); }
        // Test seam: the 32 source frames (machine voice output) the chain block of the last renderLiveBlock took as input.
        [[nodiscard]] const float* liveChainIn(size_t track, size_t channel) const
        { return track < m_trackCount && channel < 2 ? m_liveIn[track][channel].data() : nullptr; }
        // Test seam (chain-source gate): a log of what the monophonic voice of one track did in the frames of the last renderLiveBlock: every
        // note start (kind 1, `init` = the machine's init ran) and every machine block fetch (kind 0, `active` = the voice was sounding),
        // with the frame inside the block and the machine control words (Y:1.. of the family's record; TRX-BD, EFM-BD, E12-BD, P-I-BD only).
        struct VoiceLogEntry { uint8_t frame = 0, kind = 0, active = 0, init = 0; std::array<int32_t, 24> words{}; std::array<int32_t, 32> window{}; };   // window: the input words an INP machine fetch read
        // kind 2: a machine assignment of an INP track (the generic clear of the coefficient history and the machine's init run)
        static constexpr size_t voiceLogCapacity = 64;
        // Rest below hearing (Radek, 2026-10-31; replaces the exact-only idle freeze of 2026-10-28). A track whose output (the chain output the track meters
        // and the sends read, at the internal level) has stayed below restFloor for restHoldFrames and that has nothing pending stops rendering: its voice
        // and its chain are skipped with their state as it is (the chain's AM and SRR counters and the mixer gates still run) until the next event addressed
        // to the track wakes it on its frame. A Machinedrum one-shot machine rests whatever its voice does (its free-running noise and the chain's silent
        // drift stand still: the next hit is the same sound, not the same sample, docs/PERFORMANCE.md "Rest below hearing"). Every other voice must have
        // ended: a sample inside a silence, a held or releasing Monomachine or own voice, a pool with voices, a live input, the bus-reading FX machines and
        // the recorder keep their track awake. Returns and buses rest on their own tails (MixGraph). fnaIdleFreezeTest holds the render against one in
        // which no track rests. 0 hold frames = never rest (that reference). Product default: Session::restHoldFramesDefault (one second).
        static constexpr float restFloor = 1.0e-6f;   // -120 dBFS on the word scale (measured before the track handover, so the mix's x4 does not move it; -108 dBFS at the mix level), the pool's silence threshold
        void setRestHoldFrames(const uint32_t _frames) { m_restHoldFrames = _frames; m_mixGraph.setInsertRestHold(_frames != 0 ? _frames : uint32_t(internalRate)); }   // the track insert chains rest on the same hold (RC insert-tails)
        [[nodiscard]] uint32_t restHoldFrames() const { return m_restHoldFrames; }
        // The track's recovered chain as configured and the shared generated wave it may read.
        [[nodiscard]] const MdTrackBlockCandidate& trackChain(const size_t _track) const { return m_analysisMdTrackBlock[_track < maxTrackCount ? _track : 0]; }
        [[nodiscard]] const GeneratedMdWave& generatedWave() const { return m_generatedWave; }
        // True while the track is at rest (voice and chain skipped; the next event addressed to it wakes it).
        [[nodiscard]] bool trackAtRest(const size_t _track) const { return _track < m_trackCount && m_trackRest[_track] != 0; }
        // Gives a track up to save its load: it fades out behind its inserts within dropFrames, its voice stops, and once what rings in its chain has died away unheard it rests.
        // A note that starts on it meanwhile takes it back. Between blocks, on the render's thread.
        void dropTrack(size_t _track);
        [[nodiscard]] bool trackDropping(const size_t _track) const { return _track < m_trackCount && (m_drop[_track].phase == Drop::Falls || m_drop[_track].phase == Drop::Rings); }
        // Whether the track costs anything now: its voice, its chain or its inserts run.
        [[nodiscard]] bool trackWorks(const size_t _track) const { return _track < m_trackCount && (!m_trackRest[_track] || m_mixGraph.trackInsertsLive(_track)); }
        void captureVoiceLog(int track) { m_voiceLogTrack = track; m_voiceLogCount = 0; }   // test seam (chain-source gate)
        [[nodiscard]] size_t tracksAtRest() const { size_t n = 0; for(size_t t = 0; t < m_trackCount; ++t) n += m_trackRest[t] != 0; return n; }
        // Track-blocks skipped at rest since the last reset (a test and the benchmark read it).
        [[nodiscard]] uint64_t restBlocksSkipped() const { return m_restSkipped; }
        // The chain alone rests the same way under an awake voice (a Monomachine or own voice feeds the bus, not the recovered chain, which then sees zeros
        // for as long as it plays): input and output under restFloor for restHoldFrames, awake again the block its input rises. Counted here.
        [[nodiscard]] size_t chainsAtRest() const { size_t n = 0; for(size_t t = 0; t < m_trackCount; ++t) n += m_chainRest[t] != 0 && !m_trackRest[t]; return n; }
        // What a machine needs before its track may rest: Any = whenever the output is quiet (the Machinedrum one-shots), Inactive = its voice must have
        // ended (samples, Monomachine and own voices), Never = a live input, a bus-reading FX machine, the recorder.
        enum class Rest : uint8_t { Any, Inactive, Never };
        [[nodiscard]] static Rest restOf(MachineType _machine);
        [[nodiscard]] size_t voiceLogCount() const { return m_voiceLogCount; }
        [[nodiscard]] const VoiceLogEntry& voiceLog(size_t i) const { return m_voiceLog[i]; }
        // Test seam: the nine published control words (AMD AMF EQF EQG FLTF FLTW FLTQ SRR DIST) the track's chain block of the last
        // renderLiveBlock was prepared with, read at the block start (a trigger inside the block advances the control clock afterwards).
        [[nodiscard]] const std::array<uint16_t, 9>& liveChainWords(size_t track) const { return m_liveBlockWords[track < m_trackCount ? track : 0]; }
        // ---- FNA extension effects (live recovered mode only; fnaExtraFx.h) ----
        // Features the edition may use (fx::Feature bits); a track's parameters for a missing one read as off.
        void setFxMask(uint32_t mask) { m_fxMask = mask & fx::FeatureAll; }
        [[nodiscard]] uint32_t fxMask() const { return m_fxMask; }
        // The shared AUX modulation bus (chorus / flanger / phaser). Applied between blocks.
        void setAuxParams(const fx::AuxParams& params);
        // ---- Performance scenes and macros (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat); live recovered mode only) ----
        // The base value (0..127) of a performance slot target: the kit's own value, never the performance value.
        [[nodiscard]] float perfBase(perf::Kind kind, size_t track, size_t id) const;
        // The parameter writes of the next block (Word and TrackFx kinds), applied after the queued edits at the block start.
        void perfApply(const perf::Write* writes, size_t count);
        // The crossfader position a step lock (code 127) holds right now, -1 when none does (the lowest track wins).
        [[nodiscard]] int perfCrossfaderLock() const { for(size_t t = 0; t < m_trackCount; ++t) if(m_perfCrossLock[t] >= 0) return m_perfCrossLock[t]; return -1; }
        // ---- MIDI locks (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)) ----
        // Pitch bend range of a track in semitones (0..48, default 2): the reach of a Bend lock or a live bend of +-8192.
        void setBendRange(size_t _track, float _semitones);
        [[nodiscard]] float bendRange(size_t _track) const { return _track < m_trackCount ? m_bendRange[_track] : 0.0f; }
        // Live (wheel) bend -8192..8191 of a track: channel state, added to the step's Bend lock, smoothed per 32-frame block (35 % of the distance).
        void setPitchBend(size_t _track, int _value);
        // The bend the voices of a track play right now, in semitones (lock + live, smoothed, clamped to the range).
        [[nodiscard]] float pitchBendSemitones(size_t _track) const { return _track < m_trackCount ? m_bendCurrent[_track] : 0.0f; }
        // Mod (source 0, CC1) and Pressure (source 1) routes: a target lock id (a Machinedrum kit word a lock can name or a Monomachine page word
        // 72..95; modRouteDefaultTarget = the family default, resolved when the lock plays) and a depth -127..127 (0 = off). False: refused, nothing changes.
        static constexpr uint8_t modRouteDefaultTarget = 255;
        bool setModRoute(size_t _track, size_t _source, uint8_t _target, int _depth);
        [[nodiscard]] uint8_t modRouteTarget(size_t _track, size_t _source) const { return _track < m_trackCount && _source < 2 ? m_modRoutes[_track][_source].target : modRouteDefaultTarget; }
        [[nodiscard]] int modRouteDepth(size_t _track, size_t _source) const { return _track < m_trackCount && _source < 2 ? m_modRoutes[_track][_source].depth : 0; }
        // The target a route with the default target plays on a machine (data: docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands) "Default target per machine family").
        [[nodiscard]] static LockParameter defaultModTarget(MachineType _machine, size_t _source);
        [[nodiscard]] static bool validModTarget(LockParameter _target);
        [[nodiscard]] const fx::AuxParams& auxParams() const { return m_auxParams; }
        // Polyphonic pool diagnostics (docs/SEQUENCER.md (Polyphonic voice pool)): sounding voices of one track / of the pool.
        [[nodiscard]] size_t activeVoices(size_t track) const { return track < m_trackCount ? poolVoiceCount(track) : 0; }
        [[nodiscard]] size_t activeVoices() const;
        [[nodiscard]] static bool poolVoiceSustains(const MachineType machine) { return machineHooks(machine).poolSustains; }   // a NoteOff fades this machine's pool voice (10 ms); a percussive machine ignores it
        // Note ids of the sounding pool voices of a track in slot order (diagnostics and tests); returns the count.
        size_t activeNotes(size_t track, int16_t* out, size_t capacity) const;
        // Test access to the Monomachine POLY allocation: the voice the k-th note of the last trig plays, -1 beyond.
        [[nodiscard]] int mmPolyAssigned(size_t track, size_t k) const { return track < m_trackCount && k < m_mmPoly[track].prevCount ? int(m_mmPoly[track].prev[k]) : -1; }
        // The frame the k-th note of the last trig started at (its voice's frame offset, docs/MACHINES.md (Monomachine POLY: what tracks 1..5 get, and when the notes of a chord start)); 0 until it has started.
        [[nodiscard]] uint64_t mmPolyStartFrame(size_t track, size_t k) const { return track < m_trackCount && k < m_mmPoly[track].prevCount ? m_mmPoly[track].startFrame[m_mmPoly[track].prev[k]] : 0; }
        // The parameters a sounding pool voice of a polyphonic track plays with (test access): the voice of the firmware's allocation, nullptr when it is not sounding.
        [[nodiscard]] const TrackParameters* mmPolyVoiceParameters(size_t track, uint8_t voice) const
        {
            for(const auto& v : m_pool) if(v.source.active && v.track == track && v.polyIndex == int16_t(voice)) return &v.parameters;
            return nullptr;
        }
        [[nodiscard]] bool trackSounding(size_t track) const { return track < m_trackCount && m_voices[track].active; }
        // The note stack of a monophonic track: held notes, the sounding one (-1 none), and how many notes started a fresh voice / moved the pitch without a new trig (tests).
        [[nodiscard]] size_t monoHeld(size_t track) const { return track < m_trackCount ? m_monoStack[track].count : 0; }
        [[nodiscard]] int monoSoundingNote(size_t track) const { return track < m_trackCount ? m_monoStack[track].sounding : -1; }
        [[nodiscard]] uint32_t monoFreshCount(size_t track) const { return track < m_trackCount ? m_monoStack[track].fresh : 0; }
        [[nodiscard]] uint32_t monoMoveCount(size_t track) const { return track < m_trackCount ? m_monoStack[track].moves : 0; }
        [[nodiscard]] size_t polyphonyLimit(size_t track) const { return track < m_trackCount ? m_polyVoices[track] : 1; }
        // The voice mode a track runs in (the effective one; docs/POLYPHONY-AUDIT-2026-10-31.md section 8): Mono below two voices; Whole = the pool as it was
        // (whole voices summed, one recovered chain: the recovered machines, and a Monomachine machine's hardware POLY in Para and Poly alike); Para and
        // Poly for the own poly machines.
        enum class PoolMode : uint8_t { Mono = 0, Whole = 1, Para = 2, Poly = 3 };
        [[nodiscard]] PoolMode poolMode(const size_t track) const { return track < m_trackCount ? m_poolMode[track] : PoolMode::Mono; }
        [[nodiscard]] static bool ownPolyMachine(const MachineType machine) { return isMiMmSourceMachine(machine); }
        [[nodiscard]] uint8_t effectiveVoices(MachineType machine, const PolyphonyParameters& requested, bool layered = false) const;
        void setVoiceBudget(const VoiceBudget& budget);   // control thread; allocates nothing
        [[nodiscard]] const VoiceBudget& voiceBudget() const { return m_voiceBudget; }

    private:
        // Voice-owned state: everything one note needs to produce its raw source. The polyphonic pool stores
        // only this part (docs/SEQUENCER.md (Polyphonic voice pool)); the track chain history lives in Voice below.
    public:
        // The one machine state cell of a voice (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) 1.5, step b, 2026-10-28). One machine object at a time lives in `machineState`:
        // the machine's row builds it (MachineHooks::construct) when a note starts on a machine whose state TYPE the voice does not hold, and destroys the
        // previous object then. The recovered DSP's machine-change init runs over the voice memory as it is (it clears only the words it names), so the object
        // stays while the voice plays a stateless machine (GND-EMPTY, GND-SIN, GND-NS, INP, the recorder) or another machine of the same type (an EFM, E12 or
        // Monomachine kind, TRX-XT / XC, TRX-CH / OH): the next note of the held machine runs its init over its own words, as the integration tests pin
        // ("after another machine"). A machine of another type takes the cell fresh. Three small objects stay members because paths other than a note start
        // touch them: the GND raw source (any machine with the raw flag), the GND-NS generator (the pool's carrier seeds it without a note) and the INP
        // machine (assigned by a machine change, not a note). The cell is sized for the largest state (the Monomachine voice).
        static constexpr size_t machineStateBytes = std::max({sizeof(GndImRawSourceCandidate), sizeof(TrxBdCandidate), sizeof(TrxSdCandidate), sizeof(TrxXtCandidate),
            sizeof(TrxRsCandidate), sizeof(TrxB2Candidate), sizeof(EfmVoice), sizeof(TrxHatCandidate), sizeof(TrxCpCandidate), sizeof(TrxCbCandidate), sizeof(PiMaCandidate),
            sizeof(TrxCyCandidate), sizeof(TrxMaCandidate), sizeof(TrxClCandidate), sizeof(MiMmVoice<MiVaCandidate>), sizeof(MiMmVoice<MiVcfCandidate>), sizeof(MiMmVoice<MiPdCandidate>), sizeof(MiMmVoice<MiTerrCandidate>), sizeof(MiMmVoice<MiStrmCandidate>), sizeof(MiMmVoice<MiChipCandidate>),
            sizeof(MiMmVoice<MiShapCandidate>), sizeof(MiMmVoice<MiFmCandidate>), sizeof(MiMmVoice<MiFofCandidate>), sizeof(MiMmVoice<MiAddCandidate>), sizeof(MiMmVoice<MiChrdCandidate>), sizeof(MiMmVoice<MiSwrmCandidate>), sizeof(MiMmVoice<miphys::PhysSource>), sizeof(MiMmVoice<MiPartCandidate>), sizeof(MiMmVoice<MiStrCandidate>), faustStateBytes(fausttable::BuiltSlots{}), sizeof(CircuitCandidate), sizeof(MultiCandidate), sizeof(WaveCandidate), sizeof(MiMmVoice<GranularCandidate>), sizeof(MiMmVoice<Va2Candidate>), sizeof(MiMmVoice<PartialsCandidate>), sizeof(MiMmVoice<ChaosCandidate>), sizeof(MmMachineCandidate),
            sizeof(MdSamplePlayer), sizeof(TrxS2Candidate), sizeof(E12BdCandidate), sizeof(E12SingleCandidate), sizeof(E12PairCandidate), sizeof(PiBdCandidate), sizeof(PiMtCandidate),
            sizeof(PiMlCandidate), sizeof(PiSdCandidate), sizeof(PiRcCandidate), sizeof(PiCcCandidate), sizeof(PiHhCandidate), sizeof(PiRsCandidate)});
        static constexpr size_t machineStateAlign = 16;
        struct SourceVoice
        {
            float phase = 0.0f;
            float ampEnvelope = 0.0f;
            float pitchEnvelope = 0.0f;
            // A voice of the polyphonic pool: its velocity scales the voice itself (the track mixer stays neutral, docs/SEQUENCER.md (Polyphonic voice pool)).
            bool pooled = false;
            // The sample player's Sample / Slice modulation, latched at the trig (initSample): the source this voice plays (0 = the track's own) and its slice shift.
            // A held note never switches sample mid-sound.
            uint32_t smpSource = 0; int32_t smpSliceShift = 0;
            MdStreamReader mdReader;   // a streamed sample's word provider (docs/STREAMING.md S3); idle for a sample in RAM
			uint8_t mdPitchRampFrames = 0;
            // Reference-source state is separate from the legacy v1 oscillator.
            double mdReferencePhase = 0, mdReferenceAmplitude = 0, mdReferenceRamp = 0;
            double mdReferenceIncrement = 0, mdReferenceDecay = 1;
            uint8_t mdReferenceFrames = 0;
            GndRawSourceCandidate mdRawSource;
            std::array<float,32> mdRawBlock{};
            std::array<std::array<float,32>,2> mdStereoBlock{};   // a Monomachine voice's chain output per channel (the bus contribution of the track)
            size_t mdRawCursor = 32;
            // GND-NS per-track source state (a member: the pool's carrier seeds it without a note). gndKind is the machine whose
            // trigger last ran on this track (the original DSP's cached machine): NS seeds reset only when it differs from NS at a trigger.
            GndNsRawSourceCandidate mdNs;
            InpCandidate mdInp;   // the INP machine (a member: a machine change assigns it without a note, syncInpVoice)
            // The cell: an object of the state type `cellType` names (the constructing hook of that type, nullptr = empty); built and destroyed by the
            // machine rows only (initSourceVoice, resetState).
            alignas(machineStateAlign) std::byte machineState[machineStateBytes];
            void (*cellType)(SourceVoice&) = nullptr;
            void (*cellDestroy)(SourceVoice&) = nullptr;
            template<class T> [[nodiscard]] T& state() { static_assert(sizeof(T) <= machineStateBytes && alignof(T) <= machineStateAlign); return *std::launder(reinterpret_cast<T*>(machineState)); }
            template<class T> [[nodiscard]] const T& state() const { return *std::launder(reinterpret_cast<const T*>(machineState)); }
            // True when the cell holds the state type of machine m (always true for a machine without state).
            [[nodiscard]] bool holds(MachineType m) const;
            [[nodiscard]] bool holdsMm() const { return holds(MachineType::MdMmGndGndCandidate); }
            // The machine objects, named as the members they replace; each is valid only while the cell holds that machine (holds()).
            [[nodiscard]] GndImRawSourceCandidate& mdIm() { return state<GndImRawSourceCandidate>(); }
            [[nodiscard]] const GndImRawSourceCandidate& mdIm() const { return state<GndImRawSourceCandidate>(); }
            [[nodiscard]] TrxBdCandidate& mdTrx() { return state<TrxBdCandidate>(); }
            [[nodiscard]] const TrxBdCandidate& mdTrx() const { return state<TrxBdCandidate>(); }
            [[nodiscard]] TrxSdCandidate& mdTrxSd() { return state<TrxSdCandidate>(); }
            [[nodiscard]] const TrxSdCandidate& mdTrxSd() const { return state<TrxSdCandidate>(); }
            [[nodiscard]] TrxXtCandidate& mdTrxXt() { return state<TrxXtCandidate>(); }
            [[nodiscard]] const TrxXtCandidate& mdTrxXt() const { return state<TrxXtCandidate>(); }
            [[nodiscard]] TrxXtCandidate& mdTrxXc() { return state<TrxXtCandidate>(); }
            [[nodiscard]] const TrxXtCandidate& mdTrxXc() const { return state<TrxXtCandidate>(); }
            [[nodiscard]] TrxRsCandidate& mdTrxRs() { return state<TrxRsCandidate>(); }
            [[nodiscard]] const TrxRsCandidate& mdTrxRs() const { return state<TrxRsCandidate>(); }
            [[nodiscard]] TrxB2Candidate& mdTrxB2() { return state<TrxB2Candidate>(); }
            [[nodiscard]] const TrxB2Candidate& mdTrxB2() const { return state<TrxB2Candidate>(); }
            [[nodiscard]] EfmVoice& mdEfm() { return state<EfmVoice>(); }
            [[nodiscard]] const EfmVoice& mdEfm() const { return state<EfmVoice>(); }
            [[nodiscard]] TrxHatCandidate& mdTrxCh() { return state<TrxHatCandidate>(); }
            [[nodiscard]] const TrxHatCandidate& mdTrxCh() const { return state<TrxHatCandidate>(); }
            [[nodiscard]] TrxHatCandidate& mdTrxOh() { return state<TrxHatCandidate>(); }
            [[nodiscard]] const TrxHatCandidate& mdTrxOh() const { return state<TrxHatCandidate>(); }
            [[nodiscard]] TrxCpCandidate& mdTrxCp() { return state<TrxCpCandidate>(); }
            [[nodiscard]] const TrxCpCandidate& mdTrxCp() const { return state<TrxCpCandidate>(); }
            [[nodiscard]] TrxCbCandidate& mdTrxCb() { return state<TrxCbCandidate>(); }
            [[nodiscard]] const TrxCbCandidate& mdTrxCb() const { return state<TrxCbCandidate>(); }
            [[nodiscard]] PiMaCandidate& mdPiMa() { return state<PiMaCandidate>(); }
            [[nodiscard]] const PiMaCandidate& mdPiMa() const { return state<PiMaCandidate>(); }
            [[nodiscard]] TrxCyCandidate& mdTrxCy() { return state<TrxCyCandidate>(); }
            [[nodiscard]] const TrxCyCandidate& mdTrxCy() const { return state<TrxCyCandidate>(); }
            [[nodiscard]] TrxMaCandidate& mdTrxMa() { return state<TrxMaCandidate>(); }
            [[nodiscard]] const TrxMaCandidate& mdTrxMa() const { return state<TrxMaCandidate>(); }
            [[nodiscard]] TrxClCandidate& mdTrxCl() { return state<TrxClCandidate>(); }
            [[nodiscard]] const TrxClCandidate& mdTrxCl() const { return state<TrxClCandidate>(); }
            template<class S> [[nodiscard]] MiMmVoice<S>& mdMiSynth() { return state<MiMmVoice<S>>(); }
            template<class S> [[nodiscard]] const MiMmVoice<S>& mdMiSynth() const { return state<MiMmVoice<S>>(); }
            [[nodiscard]] MiMmVoice<MiVaCandidate>& mdMiVa() { return state<MiMmVoice<MiVaCandidate>>(); }
            [[nodiscard]] const MiMmVoice<MiVaCandidate>& mdMiVa() const { return state<MiMmVoice<MiVaCandidate>>(); }
            [[nodiscard]] MiMmVoice<miphys::PhysSource>& mdPhys() { return state<MiMmVoice<miphys::PhysSource>>(); }
            [[nodiscard]] const MiMmVoice<miphys::PhysSource>& mdPhys() const { return state<MiMmVoice<miphys::PhysSource>>(); }
            [[nodiscard]] CircuitCandidate& mdCircuit() { return state<CircuitCandidate>(); }
            [[nodiscard]] const CircuitCandidate& mdCircuit() const { return state<CircuitCandidate>(); }
            [[nodiscard]] MiMmVoice<Va2Candidate>& mdVa2() { return state<MiMmVoice<Va2Candidate>>(); }
            [[nodiscard]] MiMmVoice<ChaosCandidate>& mdChaos() { return state<MiMmVoice<ChaosCandidate>>(); }
            [[nodiscard]] const MiMmVoice<ChaosCandidate>& mdChaos() const { return state<MiMmVoice<ChaosCandidate>>(); }
            [[nodiscard]] MiMmVoice<PartialsCandidate>& mdPartials() { return state<MiMmVoice<PartialsCandidate>>(); }
            [[nodiscard]] const MiMmVoice<PartialsCandidate>& mdPartials() const { return state<MiMmVoice<PartialsCandidate>>(); }
            [[nodiscard]] const MiMmVoice<Va2Candidate>& mdVa2() const { return state<MiMmVoice<Va2Candidate>>(); }
            [[nodiscard]] MultiCandidate& mdMulti() { return state<MultiCandidate>(); }
            [[nodiscard]] const MultiCandidate& mdMulti() const { return state<MultiCandidate>(); }
            [[nodiscard]] WaveCandidate& mdWave() { return state<WaveCandidate>(); }
            [[nodiscard]] const WaveCandidate& mdWave() const { return state<WaveCandidate>(); }
            [[nodiscard]] MiMmVoice<GranularCandidate>& mdGranular() { return state<MiMmVoice<GranularCandidate>>(); }
            [[nodiscard]] const MiMmVoice<GranularCandidate>& mdGranular() const { return state<MiMmVoice<GranularCandidate>>(); }
            [[nodiscard]] MmMachineCandidate& mdMm() { return state<MmMachineCandidate>(); }
            [[nodiscard]] const MmMachineCandidate& mdMm() const { return state<MmMachineCandidate>(); }
            [[nodiscard]] MdSamplePlayer& mdSample() { return state<MdSamplePlayer>(); }
            [[nodiscard]] const MdSamplePlayer& mdSample() const { return state<MdSamplePlayer>(); }
            [[nodiscard]] TrxS2Candidate& mdTrxS2() { return state<TrxS2Candidate>(); }
            [[nodiscard]] const TrxS2Candidate& mdTrxS2() const { return state<TrxS2Candidate>(); }
            [[nodiscard]] E12BdCandidate& mdE12Bd() { return state<E12BdCandidate>(); }
            [[nodiscard]] const E12BdCandidate& mdE12Bd() const { return state<E12BdCandidate>(); }
            [[nodiscard]] E12SingleCandidate& mdE12Single() { return state<E12SingleCandidate>(); }
            [[nodiscard]] const E12SingleCandidate& mdE12Single() const { return state<E12SingleCandidate>(); }
            [[nodiscard]] E12PairCandidate& mdE12Pair() { return state<E12PairCandidate>(); }
            [[nodiscard]] const E12PairCandidate& mdE12Pair() const { return state<E12PairCandidate>(); }
            [[nodiscard]] PiBdCandidate& mdPiBd() { return state<PiBdCandidate>(); }
            [[nodiscard]] const PiBdCandidate& mdPiBd() const { return state<PiBdCandidate>(); }
            [[nodiscard]] PiMtCandidate& mdPiMt() { return state<PiMtCandidate>(); }
            [[nodiscard]] const PiMtCandidate& mdPiMt() const { return state<PiMtCandidate>(); }
            [[nodiscard]] PiMlCandidate& mdPiMl() { return state<PiMlCandidate>(); }
            [[nodiscard]] const PiMlCandidate& mdPiMl() const { return state<PiMlCandidate>(); }
            [[nodiscard]] PiSdCandidate& mdPiSd() { return state<PiSdCandidate>(); }
            [[nodiscard]] const PiSdCandidate& mdPiSd() const { return state<PiSdCandidate>(); }
            [[nodiscard]] PiRcCandidate& mdPiRc() { return state<PiRcCandidate>(); }
            [[nodiscard]] const PiRcCandidate& mdPiRc() const { return state<PiRcCandidate>(); }
            [[nodiscard]] PiCcCandidate& mdPiCc() { return state<PiCcCandidate>(); }
            [[nodiscard]] const PiCcCandidate& mdPiCc() const { return state<PiCcCandidate>(); }
            [[nodiscard]] PiHhCandidate& mdPiHh() { return state<PiHhCandidate>(); }
            [[nodiscard]] const PiHhCandidate& mdPiHh() const { return state<PiHhCandidate>(); }
            [[nodiscard]] PiRsCandidate& mdPiRs() { return state<PiRsCandidate>(); }
            [[nodiscard]] const PiRsCandidate& mdPiRs() const { return state<PiRsCandidate>(); }
            // The P-I handover (carryClusterBEnvelope): the two record words of the P-I machine the cell held, read before its object is destroyed.
            struct PiCarry { int32_t envelope = 0, gain = 0; bool valid = false; } piCarry;
            int32_t* piDelay = nullptr;   // a pool voice's own delay region (1,536 words); null = the track's region
            int32_t piY20 = 0;            // a pool voice's own Y:$20 scratch word (cluster B); the track's word when piDelay is null
            uint8_t gndKind = 0;
            float clickEnvelope = 0.0f;
			float velocity = 0.0f;
			float sampleEnvelope = 1.0f;
			bool sampleAttacking = false;
			double samplePosition = 0.0;
			double sampleIncrement = 1.0;
			size_t sampleStart = 0;
			size_t sampleEnd = 0;
            // Pitch multiplier the machine reads (2^(semitones/12) of the note, times the track's bend ratio while a bend is on; docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)).
            // noteRatio is the note's own part, kept so the bend can be re-applied per block without drift.
            double pitchRatio = 1.0;
            double noteRatio = 1.0;
            bool active = false;
            // A copied or moved voice carries the plain fields and the member objects but an EMPTY cell: the only copies are Session::prepare's
            // Engine copy (which resets every voice before use) and the pool vector's growth at prepare(); a machine object never travels.
            SourceVoice() = default;
            SourceVoice(const SourceVoice& o) { copyPlain(o); }
            SourceVoice& operator=(const SourceVoice& o) { if(this != &o) { resetState(); copyPlain(o); } return *this; }
            SourceVoice(SourceVoice&& o) noexcept { copyPlain(o); }
            SourceVoice& operator=(SourceVoice&& o) noexcept { if(this != &o) { resetState(); copyPlain(o); } return *this; }
            ~SourceVoice() { resetState(); }
            void resetState();   // destroys the cell's object, if any (fnaMachineAdapters.cpp)
            void copyPlain(const SourceVoice& o)
            {
                phase = o.phase; ampEnvelope = o.ampEnvelope; pitchEnvelope = o.pitchEnvelope; pooled = o.pooled; mdPitchRampFrames = o.mdPitchRampFrames;
                mdReferencePhase = o.mdReferencePhase; mdReferenceAmplitude = o.mdReferenceAmplitude; mdReferenceRamp = o.mdReferenceRamp;
                mdReferenceIncrement = o.mdReferenceIncrement; mdReferenceDecay = o.mdReferenceDecay; mdReferenceFrames = o.mdReferenceFrames;
                mdRawSource = o.mdRawSource; mdRawBlock = o.mdRawBlock; mdStereoBlock = o.mdStereoBlock; mdRawCursor = o.mdRawCursor; mdNs = o.mdNs; mdInp = o.mdInp;
                cellType = nullptr; cellDestroy = nullptr; piCarry = o.piCarry; piDelay = o.piDelay; piY20 = o.piY20; gndKind = o.gndKind; clickEnvelope = o.clickEnvelope; velocity = o.velocity;
                sampleEnvelope = o.sampleEnvelope; sampleAttacking = o.sampleAttacking; samplePosition = o.samplePosition; sampleIncrement = o.sampleIncrement;
                sampleStart = o.sampleStart; sampleEnd = o.sampleEnd; pitchRatio = o.pitchRatio; noteRatio = o.noteRatio; active = o.active;
                poolStage = o.poolStage;
            }
            // What an own-poly-machine pool voice renders (set by the pool before its render hook runs; 0 for every other voice): 0 the whole cell (source and chain,
            // the monophonic render), 1 the source alone into mdRawBlock (Para: the track chain gets the sum), 2 the source and the per-voice chain stages into
            // mdStereoBlock as gained words (Poly: the track's sample-rate reduction and delay get the sum).
            uint8_t poolStage = 0;
        };

        // The monophonic voice of a track.
        using Voice = SourceVoice;
    private:

        // One slot of the polyphonic pool: a source voice, the track parameters it was started with and the
        // bookkeeping of allocation, stealing and release.
        struct PoolVoice
        {
            SourceVoice source;
            TrackParameters parameters;
            uint64_t serial = 0;
            int16_t note = -1;
            int16_t polyIndex = -1;              // Monomachine POLY: the voice (0..voices-1) of the firmware's allocation this slot plays (docs/MACHINES.md (Monomachine note sequencer))
            uint8_t track = 0;
            uint8_t layer = 0;                   // Layers track: the layer (0..3) this voice plays; 0 on a normal track
            float level = 0;                     // peak follower of the voice output (for the quietest policy)
            uint32_t silentFrames = 0;           // consecutive inaudible frames (GND family voices end after 8192)
            bool releasing = false;
            bool stolen = false;                 // in its steal fade (stealFadeSeconds): it holds its slot, counts for no cap and is the first victim when a slot is needed
            float releaseGain = 1, releaseStep = 0;
            float lastLeft = 0, lastRight = 0;   // last output, the source of a declick tail
            ampenv::State amp{};                 // 11c: the voice's own Amp envelope (ampOn: its owner has an Amp envelope node)
            bool ampOn = false;
        };

        struct LiveEdit { uint64_t frame; uint8_t track, word; uint8_t knob; };
        struct LiveLfoConfig
        {
            bool enabled = false;
            uint8_t destTrack = 0, destParam = 0, shape1 = 0, shape2 = 0, mode = 0, destLayer = 0;
            struct Extra
            {
                bool active = false;   // derived: MdExtraLfoParameters::primary() (depth above zero and a target); not a setting
                uint8_t destTrack = 0, destParam = 0, shape1 = 0, shape2 = 0, mode = 0, sync = 0, slew = 0;
                uint8_t type = 0, shape = 0, size = 0, play = 0, output = 0, destLayer = 0;
                uint16_t rotation = 0;
                bool invert = false;                               // M6: the primary target's sign
                std::array<MdModTarget, modMoreTargetCount> more{};   // M6: targets 1..3 as set (a target at depth 0 is routed to none)
                ModEnvelopeFields env{};                              // E1: the Envelope type's fields
                ModMsegFields mseg{};                                 // E2: the MSEG type's fields
                ModChaosFields chaos{};                               // the Chaos type's fields
                bool operator==(const Extra& o) const
                { return active == o.active && destTrack == o.destTrack && destParam == o.destParam &&
                         shape1 == o.shape1 && shape2 == o.shape2 && mode == o.mode && sync == o.sync && slew == o.slew &&
                         type == o.type && shape == o.shape && size == o.size && play == o.play && output == o.output && destLayer == o.destLayer && rotation == o.rotation &&
                         invert == o.invert && more == o.more && env == o.env && mseg == o.mseg && chaos == o.chaos; }
            };
            std::array<Extra, extraLfoCount> extra{};
            bool operator==(const LiveLfoConfig& o) const
            { return enabled == o.enabled && destTrack == o.destTrack && destParam == o.destParam && destLayer == o.destLayer &&
                     shape1 == o.shape1 && shape2 == o.shape2 && mode == o.mode && extra == o.extra; }
        };
        struct LiveLfoEdit { uint64_t frame; uint8_t track; LiveLfoConfig config; };
        struct LiveMixerUpdate
        {
            uint8_t frame, track;
            bool wave;
            MixerCandidate::Controls controls;
            uint32_t transition;
            bool inverted;
        };
        static constexpr size_t liveBlock = 32;
        static constexpr size_t liveEditCapacity = 160 * (maxTrackCount / trackGroupSize);   // queues scale with the track maximum
        static constexpr size_t liveMixerCapacity = 256 * (maxTrackCount / trackGroupSize);
        void resetLiveState();
        void syncLiveWords(size_t track);
        void syncLiveMixerUi(size_t track);
        void initLiveTrack(size_t track);
        void applyLiveEdits(uint64_t blockStart);
        void readLiveWords(size_t track);
        // MSEG word ramp (TASKS 17, 2026-11-08): an MD-track word an MSEG slot moves (the nine chain words, kit params 8..16, and the four mixer words 17..20)
        // no longer steps every 384 frames: each new value is reached by a linear ramp over the next 12 blocks of 32 frames (one control tick, so the
        // trajectory is the MSEG's points joined by lines, one tick late), and a trig service of the word's track jumps at once (the restart is not smeared).
        // Words no MSEG slot targets pass through untouched (every other project bit-identical). Runs for every live track, resting or not, so the rest meets it.
        static constexpr unsigned msegRampFirst = 8, msegRampWords = 13, msegRampBlocks = 12;
        struct MsegRamp
        {
            std::array<int32_t, msegRampWords> cur{}, from{};
            std::array<uint16_t, msegRampWords> to{};
            std::array<uint8_t, msegRampWords> step{};
            uint16_t on = 0;        // the words ramped in the last block (a word newly ramped starts at its value)
            uint64_t service = 0;   // the last trig service of the track already taken as a jump
        };
        void msegRampBlock();
        [[nodiscard]] uint16_t msegRamped(size_t track, unsigned param, uint16_t raw) const
        {
            const unsigned i = param - msegRampFirst;
            return i < msegRampWords && ((m_msegRamp[track].on >> i) & 1u) ? uint16_t(m_msegRamp[track].cur[i]) : raw;
        }
        // Writes the current writer words of the track's modulated machine parameters into its runtime and smoothed records.
        void reapplyLiveMachine(size_t track);
        // Puts the nominal words (128 * knob) back for the parameters that stop being modulated.
        void restoreLiveMachine(size_t track, uint8_t mask);
        void syncLiveLfo(size_t track, bool immediate);
        void applyLiveLfoConfig(size_t track, const LiveLfoConfig& config);
        void refreshLiveModulation();
        void liveMixerFromWriter(size_t track);
        void serviceKnobEdits(size_t track);
        std::array<uint32_t, 4> liveMixerModWords(size_t track) const;
        bool liveMixerControls(size_t track, MixerCandidate::Controls& out, bool& inverted) const;
        // Machinedrum sequencer (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)): slides are streams of control-clock target writes, one per sequencer tick.
        void startSlide(size_t track, LockParameter parameter, float start, float end, uint32_t ticks, uint64_t frame);
        void cancelSlides(size_t track);
        void tickSlides(uint64_t frame);
        // MID / CTR machines
        void controlTick(uint64_t frame, bool stepStart);
        void patternStart(uint64_t frame);   // mod::Trig::PatternStart to every modulator slot (MD control pass and the MM voices)
        void controlEvent(const Event& event);
        void flushMidiTrigs();
        void controlStart(uint64_t frame);
        void controlStartDue(uint64_t blockStart);
        // Puts a control track's kit word into the control clock (the LFO modulates it): mode 0 forces all stages, 1 a smoothed knob edit, 2 a lock write.
        void pushControlWord(size_t track, unsigned parameter, int mode);
        void resetControlState();
        bool writeKitWord(size_t track, unsigned parameter, unsigned value);
        void applyParameterLockTo(TrackParameters& parameters, LockParameter parameter, float value);
        struct CtrSink;
        void liveKitLoad();
        void resetRuntimeState(bool keepMixGraph = false);   // keepMixGraph: an export keeps the configured mixer graph and strips, only their tails go
        int32_t* mmDelayMemory(const SourceVoice& voice, size_t track);
        void mmPageEditReachesVoices(size_t track, const MmMachineCandidate::Raw& before);
        void applyEvent(const Event& _event);
		void trigger(size_t _track, float _velocity, int16_t _note = -1, float _semitones = 0.0f, int16_t _mdVelocity = 0, uint8_t _flags = 0);
		void startVoice(size_t _track, float _velocity, int16_t _mdVelocity = 0, float _semitones = 0.0f);
        // One note on a track: an INP track only restarts its machine, a polyphonic track takes a pool voice, others restart the voice.
        void startTrackNote(size_t _track, float _velocity, int16_t _note, float _semitones, int16_t _mdVelocity = 0);
        // INP: puts the track's voice on its machine (a machine change runs the assignment), and runs one note on it.
        void syncInpVoice(size_t _track);
        void triggerInp(size_t _track);
        bool processInpBlock(SourceVoice& _voice, const TrackParameters& _parameters);
        void pushInputFrame();
		void applyChoke(size_t _track);
        // ---- Polyphonic voice pool (docs/SEQUENCER.md (Polyphonic voice pool)). Dormant unless a track asks for polyphony. ----
        void initSourceVoice(SourceVoice& _voice, const TrackParameters& _machine, size_t _track, float _velocity,
                             double _pitchRatio, const GndNsRawSourceCandidate::State* _nsSeed);
        void startPoolVoice(size_t _track, float _velocity, int16_t _note, float _semitones, int _polyIndex = -1, const TrackParameters* _layerRecord = nullptr, uint8_t _layer = 0);
        // Monomachine POLY voice allocation (docs/MACHINES.md (Monomachine note sequencer)): the firmware's order of voices, recorded on OS 1.32b.
        struct MmPoly
        {
            uint8_t count = 0;                    // voices the state was built for (0 = not built)
            uint8_t queueSize = 0, prevCount = 0;
            std::array<uint8_t, 64> queue{};      // free voices, next first
            std::array<uint8_t, 64> prev{};       // the voices of the last trig in allocation order
            std::array<int16_t, 64> last{};       // the pitch each voice last played (-1 none)
            std::array<bool, 64> used{};
            // The notes of the last trig whose start waits for its frame offset (docs/MACHINES.md (Monomachine POLY: what tracks 1..5 get, and when the notes of a chord start)): allocated at once, started by servicePolyStarts().
            struct Pending { uint64_t due; float velocity, semitones; int16_t note; uint8_t voice; bool scheduled; };
            std::array<Pending, 8> pending{};
            uint8_t pendingCount = 0;
            std::array<uint64_t, 64> startFrame{};   // the frame each voice's last note started at (test access)
        };
        std::array<MmPoly, maxTrackCount> m_mmPoly{};
        bool m_mmPolyPending = false;
        void mmPolyNote(size_t _track, float _velocity, int16_t _note, float _semitones, bool _newTrig);
        void mmPolyRelease(size_t _track);
        void servicePolyStarts();
        void mmPolyTrigWords(size_t _track);
        PoolVoice& allocatePoolVoice(size_t _track);
        void renderPolyTrack(size_t _track);
        MmMachineCandidate* ownChain(size_t _track);   // the track chain of an own poly machine in Para / Poly (the carrier voice's cell), built and prepared; nullptr otherwise
        void renderPolyChains();   // after the 32 frames of a block: the track chains of the Para / Poly tracks over their summed voices
        void endPoolVoice(PoolVoice& _voice, bool _declick);
        void endTrackVoices(size_t _track, bool _declick);
        void endAllVoices();
        void releasePoolNote(size_t _track, int16_t _note);
        bool polySounding(size_t _track) const;
        void noteOffMm(size_t _track, const Event& _event);
        void multiEnvelopeNote(size_t _track, bool _on);
        void triggerOne(size_t _track, float _velocity, int16_t _note, float _semitones, int16_t _mdVelocity, uint8_t _flags, bool _forward);
        void releaseMmNote(size_t _track, bool _trig = false, float _semitones = 0.0f);   // NOTE OFF of a Monomachine track (docs/MACHINES.md (Monomachine note sequencer))
        [[nodiscard]] float levelVelocity(const SourceVoice& voice) const { return m_velocityToLevel ? voice.velocity : 1.0f; }
        // The velocity a source scales its output with: the recovered mixer owns the velocity of a track's voice, so only a voice of
        // the polyphonic pool (which has no track mixer slot of its own) keeps its own.
        [[nodiscard]] float sourceVelocity(const SourceVoice& voice, const TrackParameters& parameters) const
        {
            return (!voice.pooled || isInpMachine(parameters.machine)) ? 1.0f : levelVelocity(voice);
        }
        void resetPool();
        void updatePolyphony(size_t _track, const PolyphonyParameters& _requested);
        size_t poolVoiceCount(size_t _track) const;
		void resetRuntimeTrackParameters(size_t _track);
        void beginTrackTransition(size_t _track);
        void updateMdTrack(size_t _track, bool _snap = false);
        // A track is routed through the recovered chain and mixer from its first accepted setTrackParameters on; a track never
        // given parameters is silent.
        [[nodiscard]] bool trackConfigured(size_t _track) const { return m_trackConfigured[_track]; }
        void updateMdMixer(size_t _track, bool _snap = false);
        void advanceTrackTransition(size_t _track);
        void updateMixerGates();
        uint32_t smoothingFrames() const;

		void setRuntimeParameterLock(size_t _track, LockParameter _parameter, float _value, bool _refresh = true);
		float renderMdGndSinCandidate(SourceVoice& _voice, const TrackParameters& _parameters, const GndControlCandidate::Raw* _rawOverride = nullptr);
        float renderMdGndPlainSource(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        // Monomachine bus routing (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): the tracks 16..31 sit on processors of three; each track's stereo output is kept per frame, an FX machine's input is the
        // bus the routing word selects, built from the 32 frames before the block it renders (one block of latency), and the tracks an insert FX replaces do not reach the mix.
        void mmPushStereo(size_t _track);
        void mmFxInput(SourceVoice& _voice, size_t _track);
        void readyMm(SourceVoice& voice, const TrackParameters& machine, size_t _track);
        void idleMm();
        [[nodiscard]] int32_t mmNeighbourPitch(size_t _track) const;   // the pitch SID-6581 and DPRO-WAVE read of the track before
        [[nodiscard]] bool mmConsumed(size_t _track) const;
        void idleMdGndNoise(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        // The machine hooks (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) section 2.1, step a; bodies in fnaMachineAdapters.cpp): what initSourceVoice, renderMdGndPlainSource and
        // idleMdGndNoise dispatch on, one row per machine, each hook the branch the if-ladders held before (same calls, same order, bit-exact). init = the
        // machine's part of a voice start (nullptr: nothing beyond the shared prologue); render = one 32-frame block into mdRawBlock (false = the voice ends);
        // prepared = the voice's machine object is prepared (the idle gate); idleRenders = the cached machine renders on while silent (the recovered DSP's
        // behaviour), through the same render hook. GND-SIN renders through renderMdGndSinCandidate and GND-EMPTY is silent: both rows have no voice hooks.
        // Review finding 11 (2026-10-31): the row also holds everything else the engine once switched on per machine. setWord = a lock's or a control
        // machine's effective word into the machine's raw controls (applyMachineWord; nullptr: the machine takes no word); logWords = the raw controls the
        // voice log records (nullptr: none); setKnobs = the eight positional knobs through the Session's typed setter (Session::setMachineKnobs; nullptr: no
        // knob page); notePitches = a step's NOTE moves the voice's pitch ratio (false: the sample player, the recorder, the noise and impulse sources,
        // P-I-MA, the inputs); poolSustains = a NoteOff fades the pool voice (the players, the sustained models), a percussive machine runs out by itself.
    public:
        struct MachineHooks
        {
            void (Engine::*init)(SourceVoice&, const TrackParameters&, size_t, float, double, const GndNsRawSourceCandidate::State*) = nullptr;
            bool (Engine::*render)(SourceVoice&, const TrackParameters&, size_t) = nullptr;
            bool (Engine::*prepared)(const SourceVoice&) const = nullptr;
            bool idleRenders = false;
            bool (Engine::*setWord)(TrackParameters&, size_t, uint32_t) = nullptr;
            void (*logWords)(const TrackParameters&, const GndControlCandidate::Raw*, int32_t*) = nullptr;
            bool (*setKnobs)(Session&, size_t, const std::array<double, 8>&) = nullptr;
            bool notePitches = true;
            bool poolSustains = false;
            void (*construct)(SourceVoice&) = nullptr;   // builds the machine's object in the voice's cell (nullptr: the machine keeps no cell state)
            void (*destroy)(SourceVoice&) = nullptr;     // destroys it
            // An own poly machine (MiMmVoice cells): the Monomachine chain of the voice's cell, prepared (the track chain of Para / Poly lives in the track's
            // carrier voice); nullptr for every other machine.
            MmMachineCandidate* (*ownChain)(SourceVoice&, double, const MmSharedTables&) = nullptr;
            // P12b, optional (nullptr: today's behaviour, bit-identical): hold = the note just started is a played one (a NoteOff will come), the machine may
            // hold its gate; noteOff = that note's NoteOff reaches the machine, true = it releases by itself (no pool fade).
            void (Engine::*hold)(SourceVoice&) = nullptr;
            bool (Engine::*noteOff)(SourceVoice&) = nullptr;
        };
        static const MachineHooks& machineHooks(MachineType _machine);
    private:
        void ensureCell(SourceVoice& _voice, const MachineHooks& _hooks);   // the voice's cell holds the machine's state object (built fresh when the type differs)
#define FNA_MACHINE_HOOKS(Name) \
        void init##Name(SourceVoice& voice, const TrackParameters& machine, size_t _track, float _velocity, double pitchRatio, const GndNsRawSourceCandidate::State* nsSeed); \
        bool render##Name(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track); \
        bool prepared##Name(const SourceVoice& _voice) const;
        // The word hooks (the former applyMachineWord switch, fnaMachineAdapters.cpp): one per machine or per family that shares a law.
#define FNA_MACHINE_WORD(Name) bool word##Name(TrackParameters& parameters, size_t index, uint32_t word);
        FNA_MACHINE_WORD(GndNs) FNA_MACHINE_WORD(GndIm) FNA_MACHINE_WORD(Sample) FNA_MACHINE_WORD(Recorder) FNA_MACHINE_WORD(TrxBd) FNA_MACHINE_WORD(TrxSd)
        FNA_MACHINE_WORD(TrxXt) FNA_MACHINE_WORD(TrxXc) FNA_MACHINE_WORD(TrxRs) FNA_MACHINE_WORD(TrxB2) FNA_MACHINE_WORD(Efm) FNA_MACHINE_WORD(PiMa) FNA_MACHINE_WORD(PiBd)
        FNA_MACHINE_WORD(TrxCh) FNA_MACHINE_WORD(TrxOh) FNA_MACHINE_WORD(TrxCp) FNA_MACHINE_WORD(TrxCb) FNA_MACHINE_WORD(TrxCy) FNA_MACHINE_WORD(TrxMa) FNA_MACHINE_WORD(TrxCl)
        FNA_MACHINE_WORD(PiLater) FNA_MACHINE_WORD(Inp) FNA_MACHINE_WORD(TrxS2) FNA_MACHINE_WORD(E12Bd) FNA_MACHINE_WORD(E12Single) FNA_MACHINE_WORD(E12Pair) FNA_MACHINE_WORD(Mm)
        FNA_MACHINE_WORD(MiVa) FNA_MACHINE_WORD(MiSynth) FNA_MACHINE_WORD(MiPerc) FNA_MACHINE_WORD(Phys) FNA_MACHINE_WORD(Faust) FNA_MACHINE_WORD(Circuit) FNA_MACHINE_WORD(Va2) FNA_MACHINE_WORD(Partials) FNA_MACHINE_WORD(Chaos) FNA_MACHINE_WORD(Multi)
        FNA_MACHINE_WORD(Wave) FNA_MACHINE_WORD(Granular)
#undef FNA_MACHINE_WORD
        FNA_MACHINE_HOOKS(GndNs) FNA_MACHINE_HOOKS(GndIm) FNA_MACHINE_HOOKS(TrxBd) FNA_MACHINE_HOOKS(TrxSd) FNA_MACHINE_HOOKS(TrxXt) FNA_MACHINE_HOOKS(TrxXc)
        FNA_MACHINE_HOOKS(TrxRs) FNA_MACHINE_HOOKS(TrxB2) FNA_MACHINE_HOOKS(Efm) FNA_MACHINE_HOOKS(PiMa) FNA_MACHINE_HOOKS(PiBd) FNA_MACHINE_HOOKS(TrxCh)
        FNA_MACHINE_HOOKS(TrxOh) FNA_MACHINE_HOOKS(TrxCp) FNA_MACHINE_HOOKS(TrxCb) FNA_MACHINE_HOOKS(TrxCy) FNA_MACHINE_HOOKS(TrxMa) FNA_MACHINE_HOOKS(TrxCl)
        FNA_MACHINE_HOOKS(PiLater) FNA_MACHINE_HOOKS(TrxS2) FNA_MACHINE_HOOKS(E12Bd) FNA_MACHINE_HOOKS(E12Single) FNA_MACHINE_HOOKS(E12Pair)
        template<class C> void initMiPlaits(SourceVoice& voice, const TrackParameters& machine, size_t _track, float _velocity, double pitchRatio, const GndNsRawSourceCandidate::State* nsSeed);
        template<class C> bool renderMiPlaits(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        template<class C> bool preparedMiPlaits(const SourceVoice& _voice) const;
        FNA_MACHINE_HOOKS(Sample) FNA_MACHINE_HOOKS(Recorder) FNA_MACHINE_HOOKS(Mm) FNA_MACHINE_HOOKS(MiVa) FNA_MACHINE_HOOKS(Circuit) FNA_MACHINE_HOOKS(Partials) FNA_MACHINE_HOOKS(Chaos) FNA_MACHINE_HOOKS(Multi) FNA_MACHINE_HOOKS(Wave) FNA_MACHINE_HOOKS(GrSmp) FNA_MACHINE_HOOKS(GrWave) FNA_MACHINE_HOOKS(Va2)
        void initGranular(SourceVoice& voice, const TrackParameters& machine, size_t track, float velocity, double pitchRatio, bool wave);   // the shared start of GR-SMP and GR-WAVE
        void holdCircuit(SourceVoice& voice);      // P12b: CIRCUIT's held gate (MachineHooks::hold / noteOff)
        [[nodiscard]] bool circuitStereo(size_t track) const;   // P12c: a CIRCUIT track whose row and knobs make it stereo (its handover is a pair)
        bool noteOffCircuit(SourceVoice& voice);
#undef FNA_MACHINE_HOOKS
        // The Plaits synth machines share one hook triple over the source type (fnaMachineAdapters.cpp).
        template<class S> void initMiSynth(SourceVoice& voice, const TrackParameters& machine, size_t _track, float _velocity, double pitchRatio, const GndNsRawSourceCandidate::State* nsSeed);
        template<class S> bool renderMiSynth(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        template<class S> bool preparedMiSynth(const SourceVoice& _voice) const;
        // Every Faust machine: one hook set per slot of the Faust block (the slot is a template argument; fnaMachineAdapters.cpp, engine/fnaFaustMachine.h).
        template<size_t Slot> void initFaust(SourceVoice& voice, const TrackParameters& machine, size_t _track, float _velocity, double pitchRatio, const GndNsRawSourceCandidate::State* nsSeed);
        template<size_t Slot> bool renderFaust(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        template<size_t Slot> bool preparedFaust(const SourceVoice& _voice) const;
        // The physical-model machines: one hook set per kind (the kind is a template argument).
        template<miphys::Kind K> void initPhys(SourceVoice& voice, const TrackParameters& machine, size_t _track, float _velocity, double pitchRatio, const GndNsRawSourceCandidate::State* nsSeed);
        template<miphys::Kind K> bool renderPhys(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);
        template<miphys::Kind K> bool preparedPhys(const SourceVoice& _voice) const;
        bool renderInp(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track);   // the INP machines: no init branch, no idle render
        // One frame of a voice's raw source: the part shared by the monophonic voice and a pool voice.
        StereoFrame renderSourceFrame(SourceVoice& _voice, const TrackParameters& _parameters, size_t _track,
                                      const GndControlCandidate::Raw* _rawOverride);
		void renderVoice(size_t _track);
		// Hands a track's source frame to the block route (the recovered chain runs over 32 frames at the end of the block).
		void captureTrackFrame(size_t _track, StereoFrame _source);

        GeneratedMdWave m_generatedWave;
        MmSharedTables m_mmTables;   // the Monomachine machines' tables (pitch stage, sine, SWAVE and FM+ tables), prepared in prepare()
        TrxBdFnaTransient::Window m_trxT1{}, m_trxT2{};
        TrxSdTables m_trxSdFna;
        TrxSdTables::Source m_trxSdSource = TrxSdTables::defaultOriginal() ? TrxSdTables::Source::Original : TrxSdTables::Source::Fna;
        [[nodiscard]] TrxSdCandidate::Tables trxSdTables() const
        {
            const auto view = m_trxSdFna.view(m_trxSdSource);
            return {m_generatedWave.data(), view.pitchCos, view.pitchDecay, view.window, view.clipCurve};
        }
        TrxXtFnaTables m_trxXtFna;
        [[nodiscard]] TrxXtCandidate::Tables trxXtTables() const
        {
            return {m_generatedWave.data(), m_trxXtFna.view(m_tableSource).window};
        }
        TrxB2FnaTables m_trxB2Fna;
        [[nodiscard]] EfmTables efmTables() const { return {m_generatedWave.data()}; }
        PiMaFnaTables m_piMaFna;
        InpFnaTables m_inpFna;
        [[nodiscard]] InpCandidate::Tables inpTables() const { return m_inpFna.view(m_tableSource); }
        // Host input: the last 256 frames as 24-bit words per channel, indexed by the engine frame; the supplied buffers of
        // setInput() are consumed one frame per engine frame.
        std::array<int32_t, 256> m_inputWordsLeft{}, m_inputWordsRight{};
        const float* m_inputLeft = nullptr;
        const float* m_inputRight = nullptr;
        size_t m_inputRemaining = 0;
        [[nodiscard]] PiMaCandidate::Tables piMaTables() const { return m_piMaFna.view(m_tableSource); }
        // P-I delay memory (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): the table data of the source selection, and the delay lines (1,536 words per track,
        // allocated by prepare(), cleared by prepare() and resetProject() only, shared by every P-I machine of the track;
        // 1,536 words per pool voice for a polyphonic track, cleared at the note start).
        PiFnaTables m_piFna;
        std::vector<int32_t> m_piDelay;       // m_trackCount regions (monophonic tracks)
        std::vector<int32_t> m_poolDelay;     // voicePoolCapacity regions (pool voices), allocated by prepare()
        [[nodiscard]] PiBdCandidate::Tables piBdTables() const
        {
            const auto view = m_piFna.view(m_tableSource);
            return {view.exciter, view.radius, view.decay};
        }
        [[nodiscard]] const int32_t* piControlTable() const { return m_piFna.view(m_tableSource).control; }
        pim::DelayRegion piRegion(SourceVoice& voice, const size_t track)
        {
            return {voice.piDelay ? voice.piDelay : m_piDelay.data() + track * pim::delayRegionWords, pim::delayRegionAddress(track),
                    voice.piDelay ? &voice.piY20 : &m_piScratch[track]};
        }
        std::vector<int32_t> m_piScratch;     // the Y:$20 scratch word of each monophonic track (P-I cluster B), cleared with the delay memory
        // The tables of a later P-I machine for the selected table source (the sine of cluster B comes from the generated wave).
        template<class T> static auto attachSine(T& tables, const int32_t* sine, int) -> decltype((void)tables.sine, void()) { tables.sine = sine; }
        template<class T> static void attachSine(T&, const int32_t*, long) {}
        template<class M> [[nodiscard]] typename M::Tables piTablesFor() const
        {
            auto tables = M::Tables::fromView(m_piFna.view(m_tableSource));
            attachSine(tables, m_generatedWave.data(), 0);
            return tables;
        }
        template<class T> struct PiTag { using type = T; };
        // Calls f(PiTag<Machine>{}, machine object of the voice, raw controls of `p`) for a later P-I machine type.
        template<class F> bool withPiVoice(const MachineType machine, SourceVoice& v, const TrackParameters& p, F&& f)
        {
            switch(machine)
            {
            case MachineType::MdPiMtCandidate: return f(PiTag<PiMtCandidate>{}, v.mdPiMt(), p.mdGndFamily.piMt);
            case MachineType::MdPiMlCandidate: return f(PiTag<PiMlCandidate>{}, v.mdPiMl(), p.mdGndFamily.piMl);
            case MachineType::MdPiSdCandidate: return f(PiTag<PiSdCandidate>{}, v.mdPiSd(), p.mdGndFamily.piSd);
            case MachineType::MdPiRcCandidate: return f(PiTag<PiRcCandidate>{}, v.mdPiRc(), p.mdGndFamily.piRc);
            case MachineType::MdPiCcCandidate: return f(PiTag<PiCcCandidate>{}, v.mdPiCc(), p.mdGndFamily.piCc);
            case MachineType::MdPiHhCandidate: return f(PiTag<PiHhCandidate>{}, v.mdPiHh(), p.mdGndFamily.piHh);
            case MachineType::MdPiRsCandidate: return f(PiTag<PiRsCandidate>{}, v.mdPiRs(), p.mdGndFamily.piRs);
            default: return false;
            }
        }
        // A machine change from a P-I machine to a cluster-B machine (RC, CC, HH) on a track hands over the record words the next one reads
        // without resetting them (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)): word 0x34 (the crackle envelope of cluster B, a modal accumulator of the others) to RC, CC
        // and HH, and for HH also word 0x32 (the gate gain); every other word they read is reset by the init or the trigger. The words are
        // signed 24-bit values (a source that keeps raw words is wrapped).
        void carryClusterBEnvelope(SourceVoice& v, const MachineType from, const MachineType to)
        {
            // The words were read into v.piCarry by readPiCarry() before the previous machine's object left the cell (step b); nothing to carry when the
            // previous machine was not a P-I machine.
            if(from == to || !v.piCarry.valid) return;
            const int32_t envelope = v.piCarry.envelope, gain = v.piCarry.gain;
            switch(to)
            {
            case MachineType::MdPiRcCandidate: v.mdPiRc().setRecordWord(0x34, envelope); break;
            case MachineType::MdPiCcCandidate: v.mdPiCc().setRecordWord(0x34, envelope); break;
            case MachineType::MdPiHhCandidate: v.mdPiHh().setRecordWord(0x34, envelope); v.mdPiHh().setRecordWord(0x32, gain); break;
            default: break;
            }
        }
        // Reads the handover words of the P-I machine the cell holds (the voice's last-triggered machine) into v.piCarry; valid false for any other machine.
        static void readPiCarry(SourceVoice& v)
        {
            v.piCarry = {};
            if(!v.cellType || !v.holds(MachineType(v.gndKind))) return;   // the last-triggered machine's object is the one in the cell
            auto read = [&](const auto& machine) { v.piCarry = {pim::wrap24(machine.recordWord(0x34)), pim::wrap24(machine.recordWord(0x32)), true}; };
            switch(MachineType(v.gndKind))
            {
            case MachineType::MdPiBdCandidate: read(v.mdPiBd()); break;
            case MachineType::MdPiMtCandidate: read(v.mdPiMt()); break;
            case MachineType::MdPiMlCandidate: read(v.mdPiMl()); break;
            case MachineType::MdPiSdCandidate: read(v.mdPiSd()); break;
            case MachineType::MdPiRcCandidate: read(v.mdPiRc()); break;
            case MachineType::MdPiCcCandidate: read(v.mdPiCc()); break;
            case MachineType::MdPiHhCandidate: read(v.mdPiHh()); break;
            case MachineType::MdPiRsCandidate: read(v.mdPiRs()); break;
            default: break;
            }
        }
        // Calls f(PiTag<Machine>{}, raw controls) with a mutable reference.
        template<class F> bool withPiRaw(const MachineType machine, TrackParameters& p, F&& f)
        {
            switch(machine)
            {
            case MachineType::MdPiMtCandidate: return f(PiTag<PiMtCandidate>{}, p.mdGndFamily.piMt);
            case MachineType::MdPiMlCandidate: return f(PiTag<PiMlCandidate>{}, p.mdGndFamily.piMl);
            case MachineType::MdPiSdCandidate: return f(PiTag<PiSdCandidate>{}, p.mdGndFamily.piSd);
            case MachineType::MdPiRcCandidate: return f(PiTag<PiRcCandidate>{}, p.mdGndFamily.piRc);
            case MachineType::MdPiCcCandidate: return f(PiTag<PiCcCandidate>{}, p.mdGndFamily.piCc);
            case MachineType::MdPiHhCandidate: return f(PiTag<PiHhCandidate>{}, p.mdGndFamily.piHh);
            case MachineType::MdPiRsCandidate: return f(PiTag<PiRsCandidate>{}, p.mdGndFamily.piRs);
            default: return false;
            }
        }
        [[nodiscard]] TrxB2Candidate::Tables trxB2Tables() const
        {
            return {m_generatedWave.data(), m_trxB2Fna.view(m_tableSource).hold};
        }
        MdSampleSystem m_mdSample;
        // The last 32 frames of the master output (interleaved), the recorder's internal "mix" input.
        std::array<float, 64> m_masterTail{};
        size_t m_masterTailPos = 0;
        void captureMasterTail(const float left, const float right)
        {
            m_masterTail[2 * m_masterTailPos] = left; m_masterTail[2 * m_masterTailPos + 1] = right;
            m_masterTailPos = (m_masterTailPos + 1) % 32;
        }
        bool processMdSample(SourceVoice& voice, const TrackParameters& parameters);
        bool processMdRecorder(SourceVoice& voice, const TrackParameters& parameters);
        TrxRsFnaTables m_trxRsFna;
        [[nodiscard]] TrxRsCandidate::Tables trxRsTables() const
        {
            const auto view = m_trxRsFna.view(m_tableSource);
            return {m_generatedWave.data(), view.window, view.resonator};
        }
        [[nodiscard]] TrxXtCandidate::Tables trxXcTables() const
        {
            return {m_generatedWave.data(), m_trxXtFna.view(m_tableSource).windowXc};
        }
        TrxHatFnaTables m_trxHatFna;
        TrxPitchTables m_trxPitchFna;
        [[nodiscard]] TrxHatCandidate::Tables trxHatTables() const
        {
            return {m_trxHatFna.view(m_tableSource).windows, m_trxPitchFna.view(m_tableSource)};
        }
        [[nodiscard]] TrxCpCandidate::Tables trxCpTables() const { return {m_trxPitchFna.view(m_tableSource)}; }
        TrxCbFnaTables m_trxCbFna;
        [[nodiscard]] TrxCbCandidate::Tables trxCbTables() const { return {m_generatedWave.data(), m_trxPitchFna.view(m_tableSource)}; }
        [[nodiscard]] TrxCyCandidate::Tables trxCyTables() const { return {m_trxHatFna.view(m_tableSource).windows, m_trxPitchFna.view(m_tableSource)}; }
        [[nodiscard]] TrxMaCandidate::Tables trxMaTables() const { return {m_trxPitchFna.view(m_tableSource)}; }
        [[nodiscard]] TrxClCandidate::Tables trxClTables() const { return {m_generatedWave.data(), m_trxPitchFna.view(m_tableSource)}; }
        [[nodiscard]] TrxS2Candidate::Tables trxS2Tables() const { return {m_generatedWave.data(), m_trxPitchFna.view(m_tableSource)}; }
        E12FnaTables m_e12Fna;
        [[nodiscard]] E12BdCandidate::Tables e12Tables() const { return m_e12Fna.view(m_tableSource); }
        // The pair machines' control words follow the table source (E12-RS reads its ratio table through the writer): recomputed from the knob words.
        void refreshE12PairControls();
        void refreshE12TempoControls();
        const int32_t* m_trxOverrideT1 = nullptr;
        const int32_t* m_trxOverrideT2 = nullptr;
        TableSource m_tableSource = TrxSdTables::defaultOriginal() ? TableSource::Original : TableSource::Fna;
        [[nodiscard]] TrxBdCandidate::Tables trxTables() const
        {
            if(m_trxOverrideT1 && m_trxOverrideT2) return {m_generatedWave.data(), m_trxOverrideT1, m_trxOverrideT2};
            if(m_tableSource == TableSource::Original) return {m_generatedWave.data(), TrxBdOriginalWindows::t1(), TrxBdOriginalWindows::t2()};
            return {m_generatedWave.data(), m_trxT1.data(), m_trxT2.data()};
        }
        bool eqCoefficientsFromKnobs(int eqf, int eqg, TrackEqAudioCandidate::Coefficients& out) const;
        bool eqCoefficientsFromIndices(int frequencyIndex, int gain, TrackEqAudioCandidate::Coefficients& out) const;
        bool driveFromBucket(int bucket, TrackDriveAudioCandidate::Plan& out) const;
        double m_sampleRate = internalRate;
        bool m_prepared = false;
        uint64_t m_frame = 0;
        size_t m_trackCount = trackGroupSize;   // runtime track count chosen at prepare()
        // Per-track storage on the heap (fnaHeapArray.h): built once with the Engine, never resized; at 128 tracks these arrays and the voices are
        // about 6 MB, more than a test's or a host worker's stack when a Session is a local.
        HeapArray<TrackParameters, maxTrackCount> m_tracks;
		HeapArray<TrackParameters, maxTrackCount> m_runtimeTracks;
        HeapArray<TrackParameters, maxTrackCount> m_smoothedTracks;
        HeapArray<TrackParameters, maxTrackCount> m_transitionTargets;
        std::array<uint32_t, maxTrackCount> m_trackTransitionRemaining{};
        struct MixerGate
        {
            float value = 1, target = 1;
            uint32_t remaining = 0;
        };
        std::array<MixerGate, maxTrackCount> m_mixerGates{};
        // Accent (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)): the velocity word of the track's last sequencer trig (0 = a note, `velocity` rules) and
        // whether the track enters the mixer with reversed polarity (a plain sequencer trig). m_liveInverted is the block route's
        // running copy, updated frame by frame with the mixer controls.
        std::array<int16_t, maxTrackCount> m_mdAccent{};
        std::array<bool, maxTrackCount> m_mdInverted{}, m_liveInverted{};
        // Slides: one per track and kit word (0..23 and the extra-LFO words 24..32).
        struct Slide { bool active = false, moved = false; uint16_t ticks = 0, count = 0; int32_t start = 0, increment = 0; uint64_t from = 0; };
        std::array<std::array<Slide, MdControlPass::totalWordCount>, maxTrackCount> m_slides{};
        std::array<ControlRole, maxTrackCount> m_controlRole{};
        std::array<MdMidiTrack, maxTrackCount> m_midi{};
        std::array<MdCtrlTrack, maxTrackCount> m_ctrl{};
        std::array<uint32_t, maxTrackCount> m_controlLockRows{};
        MidiOutQueue m_midiOut;
        std::array<int8_t, maxTrackCount> m_moChan = []{ std::array<int8_t, maxTrackCount> a{}; a.fill(-1); return a; }();   // per-track MIDI out channel, -1 off
        std::array<int16_t, maxTrackCount> m_moHeld = []{ std::array<int16_t, maxTrackCount> a{}; a.fill(-1); return a; }();   // the note a track holds on its channel, -1 none
        std::array<uint64_t, maxTrackCount> m_moOffAt{};   // frame the held note ends by its gate (0 = held until a NoteOff / the next trig)
        bool m_moAny = false;
        void midiOutEvent(const Event& event);
        void midiOutDue(uint64_t blockEnd);
        void midiOutRelease(size_t track, uint64_t frame);
        static constexpr size_t maximumFxWrites = 256;
        std::array<FxWrite, maximumFxWrites> m_fxWrites{};
        size_t m_fxWriteCount = 0;
        bool m_midiEverStarted = false;
        uint64_t m_midiTrigMask = 0;       // MID tracks that trigged in the frame m_midiTrigFrame, not yet sent (flushMidiTrigs)
        uint64_t m_midiTrigFrame = 0;
        std::array<uint64_t, maxTrackCount> m_ctrStartAt{};   // frame a CTR machine writes its lock rows at after a start (0 = none)
        std::array<uint32_t, maxTrackCount> m_liveSlideMask{};
        // Mixer words (17..20) and machine words (0..7) a knob edit moved since the track's last lock or restore: they take the writer path (the CPU smoother, then the
        // writer plane, docs/DSP-MD.md (MD unmodulated knob edits: mixer and machine words (review record))) like a modulated word. A lock or restore of the word snaps it (the trigger service) and takes it off.
        std::array<uint32_t, maxTrackCount> m_liveEditMask{};
        // Words (0..23) a performance scene or macro holds off their nominal value take the writer path like a modulated one; a word that
        // came back to its kit value stays on it until the writer has arrived (m_livePerfDrop), so letting go is not a jump.
        std::array<uint32_t, maxTrackCount> m_livePerfMask{}, m_livePerfDrop{};
        // The float mix graph (M1): the recovered gain law, plain float summing, no clip (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23))).
        MixGraph m_mixGraph;
        cost::Meter m_cost;
        std::array<mix::ChannelStrip, maxTrackCount> m_strips;   // per-track strip (M15): trim, HPF, EQ3, comp; flat = no processing
        std::array<mix::ChannelStrip, maxTrackCount> m_stripsR;  // the right channel's strip while a track's insert chain is stereo (RC 2026-11-02): the same settings, its own memory
        TrackMask m_stripStereo;                                 // the tracks whose last awake segment ran stereo (m_stripsR in use)
        void applyMixerControls(size_t track, const MixerCandidate::Controls& controls, bool wave, uint32_t transition);
        void applyLiveMixerUpdate(const LiveMixerUpdate& update);
        static constexpr uint32_t unityLevelWord = 1048576;   // the level word of a fader at unity (factor 8 / 2^23 * word = 1): pre-fader sends
        static constexpr float mixGuard = 16.0f;   // a runaway voice sample is held to +-16 (+24 dBFS); the graph has no other clamp
        // Preserve this step's overrides when the host changes an unrelated base control.
        // Lock codes are < 128 (the mask was 64 bits until the extension effects; codes 0..63 keep their meaning).
        static constexpr size_t lockMaskBits = 128;
        static constexpr size_t lockParameterCount = static_cast<size_t>(LockParameter::PerfCrossfader) + 1;
        static_assert(lockParameterCount <= lockMaskBits, "lock mask capacity");
        std::array<std::bitset<lockMaskBits>, maxTrackCount> m_runtimeLockMasks{};
        std::array<std::array<float, lockParameterCount>, maxTrackCount> m_runtimeLockValues{};
        // The Monomachine words a lock moved (docs/MACHINES.md (Monomachine page locks)): bit i = smoothed word i (AMP, FLT, EFX, then the SYN page at 24..31). A trig that carries a lock
        // writes the locked words at once (the original does not smooth them); the next trig writes the kit's value back at once, so the words
        // locked at the last trig are kept in m_mmRestoreWords until the next voice start has written them.
        std::array<uint32_t, maxTrackCount> m_mmLockedWords{}, m_mmRestoreWords{};
        miphys::Pool m_physPool;   // the Rings / Elements voices' slots (made in prepare(); declared before the voices so it outlives them)
        HeapArray<Voice, maxTrackCount> m_voices;   // about 25 KB per voice (one machine state cell): on the heap (fnaHeapArray.h)
        // Monomachine routing state: the stereo output of every frame of every track (the last 128, as 24-bit words), this frame's running sum, the mute/solo gate of the
        // bus contribution (a muted track feeds nothing) and the delay memory of the FX machines (0x4000 words per track, sized by prepare, cleared when the machine starts).
        // A processor is three consecutive tracks of a group of 16 (tracks 15, 31, ... sit alone), as in the original's two processors of three.
        static constexpr size_t mmHistory = 128;
        std::array<std::array<int32_t, mmHistory>, maxTrackCount> m_mmHistLeft{}, m_mmHistRight{};
        // mmPushStereo's record of zero writes: how many consecutive frames (up to 255) it has written zeros into a track's history, and the last frame it wrote.
        // At mmHistory consecutive zeros the whole history is zero and a further zero write is skipped (a non-Monomachine track's sum is always zero).
        std::array<uint8_t, maxTrackCount> m_mmHistZeroRun{};
        std::array<uint32_t, maxTrackCount> m_mmHistLastFrame{};
        std::array<std::array<float, 2>, maxTrackCount> m_mmStereoSum{};
        std::array<float, maxTrackCount> m_mmBusGate = [] { std::array<float, maxTrackCount> g{}; g.fill(1.0f); return g; }();
        std::array<float, maxTrackCount> m_mmBusTarget = [] { std::array<float, maxTrackCount> g{}; g.fill(1.0f); return g; }();
        std::vector<int32_t> m_mmFxRam;
        bool m_velocityToLevel = true;
        // The Monomachine track delay lines (2 x 16384 words, 128 KB per voice): one region per track voice and per pool voice, allocated by prepare() on the
        // control thread (never in the callback); a voice borrows its region before every block (MmMachineCandidate::setDelayMemory).
        std::vector<int32_t> m_mmDelayTracks, m_mmDelayPool;
        // Voice pool: allocated in prepare(), never resized. m_polyVoices[t] > 1 routes track t through it;
        // the track's m_voices[t] then only carries the chain history and the "any voice sounding" flag.
        std::vector<PoolVoice> m_pool;
        uint64_t m_poolSerial = 0;
        std::array<uint8_t, maxTrackCount> m_polyVoices{};
        std::array<PoolMode, maxTrackCount> m_poolMode{};
        // Layers track (docs/MULTI.md). The records of layers 2..4 per track (heap: a TrackParameters is large), and the per-track run state, all preallocated.
        // The layer buses are the four per-frame accumulators of renderPolyTrack's sum (no allocation). Layer 1 plays through the track's own chain and clock lane;
        // layers 2..4 each through a LayerLane: their own track-chain instance (an MD chain; a Monomachine voice also carries its own chain) with its own small control
        // lane (the chain's nine words and the layer's level and pan, a target, a smoothed and an effective bank, one smoother step per block), preallocated for
        // 3 layers on every track at construction. The track's Mod 1..4 are shared: a target with a layer names a word of that lane (updateLayerLanes).
        HeapArray<std::array<TrackParameters, maxLayers - 1>, maxTrackCount> m_layerParams;
        struct LayerLane
        {
            static constexpr size_t words = 11;                // 0..8 the chain (kit words 8..16: AMD AMF EQF EQG FLTF FLTW FLTQ SRR DIST), 9 the layer level, 10 the layer pan
            MdTrackBlockCandidate chain;
            std::array<std::array<float, liveBlock>, 2> in{}, out{};   // the layer bus (level-free) in, the chain out
            std::array<uint16_t, words> target{}, smooth{}, effective{};   // 14-bit words (128 * knob)
            std::array<uint16_t, 9> applied{};                 // the chain words last configured
            std::array<uint16_t, 8> machineWord{};             // the machine words (0..7) a mod moves, for the notes that start
            uint32_t quiet = 0;                                // frames the chain's in and out stayed under restFloor
            int32_t eqKey = -1, driveKey = -1;
            uint8_t machineMask = 0;                           // bit i: machine word i is moved by a mod
            uint8_t modMask = 0;                               // bit 0 level, bit 1 pan: moved by a mod this block
            bool live = false;                                 // the chain is configured for the layer
            bool chainRest = false;
        };
        HeapArray<std::array<LayerLane, maxLayers - 1>, maxTrackCount> m_layerLanes;
        TrackParameters m_layerScratch;                        // a layer record with the mod-moved machine words, for the note being started
        void updateLayerLanes(size_t track);
        void renderLayerLanes(size_t track);
        // ---- every stage swappable (docs/MODULAR-CHAIN.md 11b): effect nodes among the stages ----
        // The chain block calls runChainNodes with a range of its owner's node list (the track's inserts or a lane's list); the nodes run on the block's samples, lifted to
        // the mix level they are calibrated for (x wordToMix, exact) and back. One hook context per chain, set before each block (an Engine copy points at itself again).
        struct NodeHook { Engine* engine = nullptr; uint16_t list = 0; };
        std::array<NodeHook, maxTrackCount * maxLayers> m_nodeHooks{};
        static void runChainNodes(void* context, uint8_t first, uint8_t last, float* left, float* right);
        // Amp envelopes (docs/MODULAR-CHAIN.md 11c): the block's Amp envelope node of each owner (track list and lanes; null = none), and the per-voice envelope of a pooled owner.
        void ampBeginBlock();
        void ampStartVoice(PoolVoice& voice, size_t track, uint8_t layer, float velocity);
        float ampVoiceGain(PoolVoice& voice, size_t track);
        bool ampNoteOff(PoolVoice& voice);   // true = the amp gates the voice fully: its own release is the amp's
        std::array<std::array<mix::AmpEnvInsert*, maxLayers>, maxTrackCount> m_ampNode{};
        bool m_ampAny = false;
        void hookChain(MdTrackBlockCandidate& chain, size_t track, size_t layer);
        // The chain layout of a record (what changes the signal path of its chain): stage bypass, stage order, node split, Monomachine groups out.
        struct ChainLayout
        {
            uint8_t bypass = 0, order = 0, mm = 0; std::array<uint8_t, 4> before{};
            static ChainLayout of(const TrackParameters& p) { return { p.stageBypass, p.stageOrder, p.mdGndFamily.mm.chainBypass, p.nodesBefore }; }
            void to(TrackParameters& p) const { p.stageBypass = bypass; p.stageOrder = order; p.mdGndFamily.mm.chainBypass = mm; p.nodesBefore = before; }
            bool operator==(const ChainLayout& o) const { return bypass == o.bypass && order == o.order && mm == o.mm && before == o.before; }
            bool operator!=(const ChainLayout& o) const { return !(*this == o); }
        };
        // A layer's new chain layout while its track plays waits for the bottom of the track's dip (the rest of the record lands at once).
        HeapArray<std::array<ChainLayout, maxLayers - 1>, maxTrackCount> m_layerLayout;
        std::array<uint8_t, maxTrackCount> m_layerLayoutPending{};   // bit l - 1: layer l's layout waits
        void startChainDip(size_t track);
        void applyLayerLayouts(size_t track);
        struct LayerState
        {
            uint32_t rr = 0;                                  // round-robin counter
            uint32_t rng = 0x9e3779b9u;                       // Random: the track's own xorshift32, seeded at reset (never std random)
            std::array<float, maxLayers> targetL{}, targetR{}, gainL{}, gainR{};   // layer gain per channel: target set on the control side, gain smoothed per frame
            std::array<std::array<std::array<float, liveBlock>, 2>, maxLayers> frameGain{};   // this block's per-frame gain of each layer per channel (applied after the layer's chain)
            std::array<float, maxLayers> levelMod{}, panMod{};   // the layer's level / pan as a mod moves them (0..127), negative = the fields rule
            std::array<float, maxLayers> peak{};              // this block's bus peak (word scale)
            std::array<uint32_t, maxLayers> quiet{};          // frames the bus has stayed under restFloor
            uint8_t rest = 0;                                 // bit l: layer l's bus rests
            // The parameter locks of the trig being played, per layer 2..4 (a lock event with `layer` 1..3; the trig's ResetTrackParameters clears them): applied to the record the layer's note starts with.
            static constexpr size_t maxLayerLocks = 16;
            struct LayerLock { LockParameter parameter = LockParameter::Frequency; float value = 0.0f; };
            std::array<std::array<LayerLock, maxLayerLocks>, maxLayers - 1> locks{};
            std::array<uint8_t, maxLayers - 1> lockCount{};
            // Chaos mode: the track's attractor (fnaModChaos.h), advanced one block at a time while the track is live, and its position (x, y in -1..1) as the last block left it.
            mod::chaos::State chaos;
            float chaosX = 0.0f, chaosY = 0.0f;
        };
        std::array<LayerState, maxTrackCount> m_layerState{};
        void refreshLayerTargets(size_t track, bool snap);
        void startLayerNotes(size_t track, float velocity, int16_t note, float semitones);
        void setLayerLock(size_t track, size_t layer, LockParameter parameter, float value);   // a lock of layer 2..4 (layer 1..3)
        void resetLayerState(size_t track);
        void mixLayers(size_t track, const std::array<StereoFrame, maxLayers>& bus, uint8_t voiced, StereoFrame& sum);
        // Per track, the pool slots that may hold one of its voices (bit i = slot i; a superset of the active ones, set when allocatePoolVoice gives the slot to the
        // track, cleared by renderPolyTrack when it finds the slot idle or taken by another track): the per-frame scan visits these, in slot order, not all 64.
        std::array<uint64_t, maxTrackCount> m_poolTrackMask{};
        [[nodiscard]] uint64_t poolSlotsOf(const size_t track) const { return m_poolTrackMask[track]; }
        VoiceBudget m_voiceBudget = defaultVoiceBudget;
        // Para / Poly: the per-frame sum of the track's voices (Para: the source floats, one channel; Poly: the gained words per channel, exact in double),
        // the last summed word of each channel (word 0 of the next 17-word block) and whether the track chain runs at the end of this block.
        std::array<std::array<std::array<double, liveBlock>, 2>, maxTrackCount> m_polyIn{};
        std::array<std::array<int32_t, 2>, maxTrackCount> m_polyLast{};
        std::array<uint8_t, maxTrackCount> m_polyChainDue{};
        // Note stack of each monophonic track (preallocated; the audio thread allocates nothing). Oldest entry first.
        static constexpr size_t monoStackDepth = 16;
        struct MonoEntry { int16_t note = -1; float semitones = 0.0f; float velocity = 1.0f; };
        struct MonoStack { std::array<MonoEntry, monoStackDepth> held{}; uint8_t count = 0; int16_t sounding = -1; uint32_t fresh = 0, moves = 0; };
        std::array<MonoStack, maxTrackCount> m_monoStack{};
        bool monoNote(const Event& event);                 // true: handled (a Trigger always; a NoteOff while notes stay held)
        void monoMove(size_t track, const MonoEntry& entry);
        void monoClear(size_t track) { m_monoStack[track].count = 0; m_monoStack[track].sounding = -1; }
        stream::Streams* m_streams = nullptr;
        void (*m_streamWait)(void*) = nullptr; void* m_streamWaitContext = nullptr;
        std::array<MultiPlan*, maxTrackCount> m_multiPlans{};   // MULTI: the plan of each track (owned by the Session)
        std::array<float, maxTrackCount> m_polyTailLeft{}, m_polyTailRight{};
        std::array<uint8_t, maxTrackCount> m_polyTailFrames{};
        std::array<MdTrackBlockCandidate, maxTrackCount> m_analysisMdTrackBlock{};
        // Rest below hearing (see setRestHoldFrames): the quiet run of each track's output, whether it rests, the resting tracks of this block as a list
        // (their gate steps run per frame) and how many blocks of zeros they already wrote.
        std::array<uint32_t, maxTrackCount> m_restQuiet{};
        static constexpr uint32_t dropFrames = 896, dropRingFrames = 1024, dropBackFrames = 128;   // 20 ms out, 23 ms for the chain to ring out, 3 ms back
        struct Drop
        {
            enum Phase : uint8_t { None, Falls, Rings, Returns };
            Phase phase = None;
            uint32_t frames = 0;   // of Rings
            float gain = 1.0f, next = 1.0f;   // at the block's start and end
        };
        std::array<Drop, maxTrackCount> m_drop{};
        void dropStep(size_t track);
        void dropApply(size_t track, float* left, float* right, size_t begin, size_t end) const;
        std::array<uint8_t, maxTrackCount> m_trackRest{};
        // The tracks the per-frame voice loop visits (routed = configured in live mode, and not at rest), ascending: rebuilt at every block start, changed in the block
        // by wakeTrack and by a route switch (awakeSync). With 128 prepared tracks and a few playing the loop walks the few, not the 128 (PERF-AUDIT.md 2.3).
        std::array<uint16_t, maxTrackCount> m_awake{};
        std::array<uint8_t, maxTrackCount> m_awakeIn{};
        size_t m_awakeCount = 0;
        uint32_t m_awakeVersion = 0;
        void awakeRebuild();
        void awakeSync(size_t track);
        std::array<uint32_t, maxTrackCount> m_chainQuiet{};   // the chain alone: consecutive frames of input and output under the floor
        std::array<uint8_t, maxTrackCount> m_chainRest{};     // 1 = the chain is skipped (its input stays under the floor)
        std::array<uint8_t, maxTrackCount> m_restZeroRun{};   // consecutive blocks the track rested (saturates): once the whole bus history is zeros its fill is skipped
        std::array<uint16_t, maxTrackCount> m_restList{};
        size_t m_restCount = 0;
        // The resting tracks whose two gates still move (a gate ramp running, the Monomachine bus gate off its target): only these take the per-frame gate step. The rest
        // hold both gates still, so their m_liveGate frames are written once at block start (a gate step that leaves the gate's bits as they were leaves them so for every frame).
        std::array<uint16_t, maxTrackCount> m_restDyn{};
        std::array<uint8_t, maxTrackCount> m_restIsDyn{};
        size_t m_restDynCount = 0;
        bool restGateMoves(size_t track) const;
        void restRecheckGates();
        uint64_t m_restSkipped = 0;
        uint32_t m_restHoldFrames = 0;
        [[nodiscard]] bool restable(size_t track) const;
        void restBlockStart();
        void restGateStep(size_t frame);
        void wakeTrack(size_t track);
        void restEndBlock();
        void mmBusGateStep(const size_t i) { auto& gate = m_mmBusGate[i]; const float target = m_mmBusTarget[i], step = 1.0f / 220.0f; gate += std::clamp(target - gate, -step, step); }
        bool m_analysisMdTrackBlockPrepared = false;
        std::array<bool, maxTrackCount> m_trackConfigured{};
        std::array<bool, maxTrackCount> m_mdMixerActive{};   // the track's mixer controls were configured (the first configuration is not ramped)
        // Live block route state. Not copied cheaply on purpose: held by value like the rest.
        uint32_t m_kitLoadCount = 0;
        int32_t m_lastKitLoad = -1;
        bool m_liveMode = false, m_liveCapture = false, m_liveDefer = false, m_liveInEvent = false;
        uint64_t m_liveEditFrame = 0;
        uint8_t m_liveFrame = 0;
        MdControlClock m_liveClock;
        std::array<bool, maxTrackCount> m_liveBlockTrack{};
        std::array<std::array<uint16_t, 9>, maxTrackCount> m_liveBlockWords{};
        std::array<MsegRamp, maxTrackCount> m_msegRamp{};
        std::array<uint16_t, maxTrackCount> m_msegMask{};   // per destination track: the ramped words (bit i = kit param 8 + i), rebuilt every block
        // The machine the track's DSP2 voice last played, kept rendering while another machine is assigned without a note (the DSP2 dispatcher runs the
        // cached machine every block; only a note changes it, docs/DSP-MD.md (MD chain with a real machine source: review record (audit gap 2; gaps 6, 7, 9 in part)) gap 7): its parameters at the assignment change, used for the
        // silent render of the idle voice until the next note or until the same machine is assigned again.
        // Notes of the block route wait for the DSP2 pass that reads their command word: a note at frame f starts its machine block at a block boundary
        // (docs/DSP-MD.md (Note latch: which DSP block a trig lands in)). The clock's service request is made at f; the voice starts at the boundary.
        struct PendingNote { size_t track = 0; float velocity = 1.0f; int16_t note = -1; float semitones = 0.0f; int16_t mdVelocity = 0; uint64_t frame = 0; bool forwarded = false; };
        static constexpr size_t pendingNoteCapacity = 64;
        std::vector<PendingNote> m_pendingNotes;   // sized by prepare() (tests hold many sessions on the stack)
        size_t m_pendingNoteCount = 0;
        bool m_liveApplyingNotes = false;
        uint64_t noteLatchFrame(size_t track, uint32_t lead) const;
        uint64_t noteLatchFrameAt(uint64_t frame, size_t track, uint32_t lead) const;
        void applyDueNotes(uint64_t blockStart);
        void startNoteNow(const PendingNote& note);
        struct AwayMachine { bool valid = false; TrackParameters params{}; };
        std::vector<AwayMachine> m_away;   // sized by prepare() (an Engine is also created on the stack by tests: 64 x 3.2 kB would not fit next to the rest)
        int m_voiceLogTrack = -1;
        std::array<uint32_t, maxTrackCount> m_playedSource{};   // the source (slot, or RAM buffer + ramFlag) each sample-player track played at its last trig (0 = none), for the snapshot
        bool m_voiceLogAssign = false, m_voiceLogWindowSet = false;
        std::array<int32_t, 32> m_voiceLogWindow{};
        size_t m_voiceLogCount = 0;
        std::array<VoiceLogEntry, voiceLogCapacity> m_voiceLog{};
        void logVoice(const TrackParameters& parameters, uint8_t kind, bool active, bool init, const GndControlCandidate::Raw* rawOverride = nullptr);
        std::array<std::array<uint16_t, 9>, maxTrackCount> m_liveWords{};
        std::array<std::array<uint8_t, MdControlPass::totalWordCount>, maxTrackCount> m_liveIntent{};
        // LFO configuration: what the engine intends (latest setter) and what the clock runs, plus the
        // queue of changes stamped with the host horizon. A parameter (kit word) is "modulated" when an
        // enabled LFO of a routed track targets it; only then do the writer words replace the nominal ones.
        static constexpr size_t liveLfoEditCapacity = 64 * (maxTrackCount / trackGroupSize);
        std::array<LiveLfoConfig, maxTrackCount> m_liveLfoIntent{}, m_liveLfoApplied{};
        std::array<LiveLfoEdit, liveLfoEditCapacity> m_liveLfoEdits{};
        size_t m_liveLfoEditCount = 0;
        std::array<uint32_t, maxTrackCount> m_liveModMask{};
        std::array<bool, maxTrackCount> m_liveRawValid{};
        // Machine parameters 0..7 currently replaced by the machine writer's words (bit i = parameter i) and those words.
        std::array<uint8_t, maxTrackCount> m_liveMachineMask{};
        std::array<std::array<uint16_t, 8>, maxTrackCount> m_liveMachineWords{};
        std::array<GndControlCandidate::Raw, maxTrackCount> m_liveRaw{};
        std::array<std::array<uint16_t, 4>, maxTrackCount> m_liveMixerWords{};
        uint32_t m_liveTempoScalar = 120u * 24u;
        struct { bool valid = false; uint64_t frame = 0; uint32_t scalar = 0; } m_liveTempoPending;
        struct { bool valid = false; uint64_t frame = 0; } m_liveStartPending;
        std::array<int32_t, maxTrackCount> m_liveEqKey{}, m_liveDriveKey{};
        std::array<std::array<std::array<float, liveBlock>, 2>, maxTrackCount> m_liveIn{}, m_liveOut{};
        std::array<SourceNoise, maxTrackCount> m_srcNoise{};   // source noise of the tracks whose source is not an MM-chain cell (those carry it inside MmMachineCandidate)
        void renderSourceNoise();   // docs/MODULAR-CHAIN.md "Source noise": adds the noise to the chain input of every such track that has Noise > 0
        TrackMask m_signalZero;   // m_trackSignal[t] holds exact zeros from a resting block (the handover writes it once, not every block)
        // Layers track (docs/MULTI.md): its handover is a pair, so the layers' pan reaches the strip. m_trackSignalR is the right channel (the chain's right output x gate), m_trackStereoIn the layered tracks.
        std::array<std::array<float, liveBlock>, maxTrackCount> m_trackSignalR{};
        TrackMask m_trackStereoIn;
        std::array<std::array<float, liveBlock>, maxTrackCount> m_trackSignal{};   // the handover signal of renderTracks (R2): chain out x level gate, clamped (the inversion is applied in mixBlock)
        double m_projectRate = internalRate;   // the mix graph's rate (setProjectRate)
        std::array<std::array<float, liveBlock>, maxTrackCount> m_liveGate{};
        std::array<bool, maxTrackCount> m_liveRecovered{};
        TrackMask m_tapMask, m_tapRemove, m_tapDirty;   // m_tapDirty: the taps written in the last block (cleared once more after their tap ends)
        std::array<std::array<std::array<float, liveBlock>, 2>, maxTrackCount> m_tapOut{};
        TrackListen m_listen;                                   // Level tracks listening: fixed storage, idle unless listenStart
        struct PrintTap { uint32_t kind = 0; size_t index = 0; float* left = nullptr; float* right = nullptr; size_t capacity = 0, at = 0; bool armed = false; };
        PrintTap m_print;                                       // print to slot: off unless printArm
        std::array<std::array<float, liveBlock>, 2> m_printTrack{};   // the dry tap of the printed track (an asleep segment leaves it silent)
        void printAppend(const float* left, const float* right)
        {
            if(!m_print.armed || m_print.at >= m_print.capacity) return;
            const size_t n = std::min(liveBlock, m_print.capacity - m_print.at);
            std::copy_n(left, n, m_print.left + m_print.at); std::copy_n(right, n, m_print.right + m_print.at);
            m_print.at += n;
        }
        std::array<std::array<float, liveBlock>, 2> m_listenTap{};   // the dry tap of one untapped track while listening
        std::array<float, maxTrackCount> m_meterPeak{}, m_meterSq{};     // E2: per track, last block (peak of the pre-fader sample, sum of squares)
        std::array<LiveEdit, liveEditCapacity> m_liveEdits{};
        size_t m_liveEditCount = 0;
        // ---- modular chain C1 (docs/MODULAR-CHAIN.md section 5): the 10 ms dip ----
        // An edit of a track's nodes while the track plays (a kind set, replaced or emptied, or any later value of a track insert) is queued, the track's signal ramps to 0 over 5 ms,
        // the queue is applied at the bottom, and the signal ramps back over 5 ms. A track that did not play in the last block (nothing to click) applies at once, so a project that is
        // being set up or loaded renders exactly as before. Preallocated; no allocation, no lock (the queue is written and read on the thread that renders / receives the commands).
        struct ChainEdit { uint8_t track; uint8_t slot; uint16_t id; float value; uint8_t layer = 0; };   // layer 1..3: an effect node of a layer lane (setLayerInsert)
        static constexpr size_t chainEditCapacity = 1024;
        std::array<ChainEdit, chainEditCapacity> m_chainEdits{};
        size_t m_chainEditCount = 0;
        struct ChainDip { uint32_t position = 0; uint8_t phase = 0; };   // phase 0 idle, 1 down, 2 up, 3 held at 0 until the next block (a new stage order is made there, C5); position in frames inside the phase
        std::array<ChainDip, maxTrackCount> m_chainDip{};
        // Modulation targets of the free nodes (C4, fnaNodeMod.h, docs/MODULAR-CHAIN.md section 5): the base value the project sent per node knob (restored when
        // no target moves it any more), the last effective word played, and the words the engine owns (a live target moved them) per track.
        std::array<std::array<float, nodemod::wordCount>, maxTrackCount> m_nodeBase{};
        // 11d: node-knob locks of the trig being played (grid 0..127; bit w of m_nodeLocked), and the layer lanes' node knobs: their project values (real) and locks
        std::array<uint64_t, maxTrackCount> m_nodeLocked{};
        // the perfect generator (2026-11-08): a trig's Distance (bit 0) / Height (bit 1) strip lock, and the project's values to put back at the next trig
        std::array<uint8_t, maxTrackCount> m_stripLocked{};
        std::array<std::array<float, 2>, maxTrackCount> m_stripSaved{};
        std::array<std::array<float, nodemod::wordCount>, maxTrackCount> m_nodeLockGrid{};
        std::array<std::array<uint64_t, maxLayers - 1>, maxTrackCount> m_laneNodeLocked{};
        std::array<std::array<std::array<float, nodemod::wordCount>, maxLayers - 1>, maxTrackCount> m_laneNodeBase{}, m_laneNodeLockGrid{};
        float nodeBaseEff(size_t track, unsigned word) const;
        void nodePush(size_t track, unsigned word);
        void nodeLock(size_t track, unsigned word, float grid);
        void nodeUnlockAll(size_t track);
        void laneNodeLock(size_t track, size_t layer, unsigned word, float grid);
        void laneNodeUnlockAll(size_t track);
        void laneNodeKindSet(size_t track, size_t layer, size_t slot, uint16_t kind);
        void laneNodePush(size_t track, size_t layer, unsigned word);
        void nodeMacroBlock();   // 11d: the Layers macros' share of the node knobs, once a block
        std::array<std::array<std::array<int16_t, nodemod::wordCount>, maxLayers>, maxTrackCount> m_nodeMacro{};   // grid steps the macros add to a node knob (layer 0 = the track's nodes)
        std::array<uint8_t, maxTrackCount> m_nodeMacroAny{};
        void laneNodeParamSet(size_t track, size_t layer, size_t slot, uint16_t id, float value);
        std::array<std::array<uint16_t, nodemod::wordCount>, maxTrackCount> m_nodeLast{};
        std::array<uint64_t, maxTrackCount> m_nodeOwned{};
        void nodeKindSet(size_t track, size_t slot, uint16_t kind);
        void nodeParamSet(size_t track, size_t slot, uint16_t id, float value);
        void applyNodeModulation();
        std::bitset<maxTrackCount> m_trackPlayed;   // this track ran its strip in the last block
        // ---- Roll declick (2026-11-01, docs/MIXER.md "Click-free changes") ----
        // A new machine for a track that plays (a Roll, a kit or sound load) waits for the bottom of the same 10 ms dip: the whole record is kept here
        // (preallocated, one per track, the newest wins), the track ramps to 0 over 5 ms, the bottom holds 0 to the end of that block (dip phase 3), and
        // the next block applies the record before its first frame (applyPendingTracks), so the new machine starts at gain 0 and ramps up. One engine:
        // the old voice is cut at the bottom, nothing renders twice. A track that did not play takes the change at once (a project being set up or
        // loaded renders exactly as before); the same machine never waits (its knobs glide on the control smoother, the mixer on the 5 ms ramp).
        HeapArray<TrackParameters, maxTrackCount> m_pendingTracks;
        std::bitset<maxTrackCount> m_pendingTrack;
        [[nodiscard]] static bool validTrackParameters(const TrackParameters& _parameters);
        bool applyTrackParameters(size_t _track, const TrackParameters& _parameters);
        [[nodiscard]] bool awayHolds(size_t _track) const;
        void applyPendingTracks();
        // A narrow edit of a track whose new machine still waits lands on the new record: the waiting record is applied first (at once, mid-dip).
        bool settledTrack(size_t _track)
        {
            if(_track >= m_trackCount) return false;
            if(m_pendingTrack.test(_track)) { m_pendingTrack.reset(_track); applyTrackParameters(_track, m_pendingTracks[_track]); }
            return true;
        }
        [[nodiscard]] uint32_t chainDipFrames() const { return std::max<uint32_t>(1, uint32_t(m_sampleRate * 0.005 + 0.5)); }
        // true = queued. Only edits that change what runs wait: a kind (id 0), and every value after one of this track is already waiting (order is kept).
        bool chainEditDeferred(size_t _track, size_t _slot, uint32_t _id, float _value, uint8_t _layer = 0)
        {
            if(_track >= m_trackCount || _slot >= mix::maxTrackInserts || _id > 0xffff) return false;
            auto& dip = m_chainDip[_track];
            const bool waiting = dip.phase == 1;
            if(!waiting && !(_id == 0 && m_trackPlayed.test(_track))) return false;
            if(m_chainEditCount >= m_chainEdits.size()) return false;   // full: apply at once rather than lose an edit
            if(_id == 0 && !waiting)
            {
                // an edit that changes nothing does not dip
                if(_value == float(m_mixGraph.trackInsertKind(m_mixGraph.laneIndex(_track, _layer), _slot))) return false;
                dip = ChainDip{ dip.phase == 3 ? chainDipFrames() : dip.phase == 2 ? chainDipFrames() - std::min(dip.position, chainDipFrames()) : 0u, 1 };   // an edit during the way back up turns round at the same gain
            }
            m_chainEdits[m_chainEditCount++] = { uint8_t(_track), uint8_t(_slot), uint16_t(_id), _value, _layer };
            return true;
        }
        void applyChainEdits(size_t _track)
        {
            size_t kept = 0;
            for(size_t i = 0; i < m_chainEditCount; ++i)
            {
                const auto& e = m_chainEdits[i];
                if(e.track == _track) { if(e.layer != 0) applyLayerInsert(e.track, e.layer, e.slot, e.id, e.value); else applyNodeInsert(true, e.track, e.slot, e.id, e.value); }
                else m_chainEdits[kept++] = e;
            }
            m_chainEditCount = kept;
        }
        std::array<LiveMixerUpdate, liveMixerCapacity> m_liveMixer{};
        std::array<int16_t, liveMixerCapacity> m_liveMixerNext{};      // per-track chain through m_liveMixer, in frame order
        std::array<int16_t, maxTrackCount> m_liveMixerHead{};
        size_t m_liveMixerCount = 0;
        // ---- FNA extension effects (fnaExtraFx.h) ----
        struct FxRuntime
        {
            fx::TrackFx source{};     // the ungated parameters this runtime was planned from
            fx::TrackFx fx{};         // gated by the edition mask
            uint32_t mask = fx::FeatureAll;   // the mask `fx` was gated with (fx is a function of source and mask, so equal source and mask need no comparison of the gated copy)
            fx::PunchPlan punch{};
            float auxAmt = 0;
            bool active = false, punchOn = false;
        };
        struct FxEdit { uint8_t frame, track; fx::TrackFx fx; };
        static constexpr size_t fxEditCapacity = 256;
        void syncFxRuntime(FxRuntime& runtime, size_t track, const fx::TrackFx& source);
        void fxBeginBlock();
        void fxNoteEdit(size_t track, size_t frame);
        void fxProcessTrack(size_t track);
        void fxFinishBlock(const std::array<float*, MixerCandidate::BusCount>& outputs);
        void applyPerfWrites();
        std::array<int16_t, maxTrackCount> m_perfCrossLock = []{ std::array<int16_t, maxTrackCount> a{}; a.fill(-1); return a; }();
        // MIDI locks (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)). Bend: the step's lock part (reset by the next trig) + the live part (channel state), in bend units; the target and
        // the smoothed current bend in semitones; the ratio the voices read (1 while there is no bend, so an unbent project renders bit for bit).
        struct ModRoute { uint8_t target = modRouteDefaultTarget; int8_t depth = 64; };
        std::array<std::array<ModRoute, 2>, maxTrackCount> m_modRoutes = []{ std::array<std::array<ModRoute, 2>, maxTrackCount> a{}; for(auto& t : a) t[1].depth = 32; return a; }();
        std::array<float, maxTrackCount> m_bendRange = []{ std::array<float, maxTrackCount> a{}; a.fill(2.0f); return a; }();
        std::array<int16_t, maxTrackCount> m_bendLock{}, m_bendLive{};
        std::array<float, maxTrackCount> m_bendCurrent{}, m_bendTarget{};
        std::array<double, maxTrackCount> m_bendRatio = []{ std::array<double, maxTrackCount> a{}; a.fill(1.0); return a; }();
        bool m_bendAny = false;   // a track has a bend on or still gliding: advanceBend runs at the block start
        void applyMidiLock(size_t _track, LockParameter _parameter, float _value, bool _refresh);
        void retargetBend(size_t _track, bool _snap);
        void applyBendRatio(size_t _track);
        void advanceBend();
        [[nodiscard]] int modRouteBase(size_t _track, LockParameter _target) const;
        std::array<perf::Write, perf::slotCount * 2> m_perfWrites{};
        size_t m_perfWriteCount = 0;
        uint32_t m_fxMask = fx::FeatureAll;
        std::array<FxRuntime, maxTrackCount> m_fxLive{}, m_fxPost{};
        std::array<fx::PunchState, maxTrackCount> m_fxPunch{};
        std::array<RelaxedCounter, maxTrackCount> m_nonFinite{};
        RelaxedCounter m_nonFiniteMix{};
        std::array<fx::TrackFx, maxTrackCount> m_fxShadow{};
        std::array<FxEdit, fxEditCapacity> m_fxEdits{};
        size_t m_fxEditCount = 0;
        std::array<TrackMask, liveBlock> m_fxTrigBits{};   // which tracks triggered at each frame of the block (the Duck inserts read it)
        std::array<std::array<float, maxTrackCount>, liveBlock> m_fxTrigVel{};
        // Amp envelopes (docs/MODULAR-CHAIN.md 11c): the note offs of the block per frame, and per track whether its last trig ends by a note off.
        std::array<TrackMask, liveBlock> m_fxOffBits{};
        std::array<uint8_t, maxTrackCount> m_ampNoted{};
        std::array<std::array<float, liveBlock>, maxTrackCount> m_fxAuxAmt{};
        std::array<bool, maxTrackCount> m_fxAuxTrack{};
        std::array<std::array<float, liveBlock>, 2> m_auxIn{}, m_auxOut{};
        bool m_fxAuxSends = false;
        fx::AuxParams m_auxParams{};
        fx::AuxBus m_aux{};
    };
}
