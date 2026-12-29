// The machine hooks (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) section 2.1, step a, 2026-10-28; review finding 11, 2026-10-31): one row per machine, each
// hook the branch an engine dispatcher held before, moved here verbatim (same calls, same order; the golden hashes and every per-machine integration test
// prove it). The voice hooks (init / render / prepared) came from Engine::initSourceVoice, renderMdGndPlainSource and idleMdGndNoise; the word hook from
// Engine::applyMachineWord, the log writer from Engine::logVoice, the knob hook from Session::setMachineKnobs, the two flags from notePitchesMachine and
// Engine::poolVoiceSustains. The dispatchers read the row (Engine::machineHooks) and keep only the shared prologue and epilogue. A new native machine
// adds its hooks here and its row in the table below, next to its JSON row (fnaMachines.mjs); nothing else in the engine names it.
#include <cstdlib>
#include "fnaEngineInternal.h"
#include "fnaSession.h"

namespace fna
{
    using namespace engineDetail;

    // ---- GND-NS --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initGndNs(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double, const GndNsRawSourceCandidate::State* const nsSeed)
    {
        if(!voice.mdNs.prepared()) voice.mdNs.prepare(m_sampleRate);
        voice.mdNs.setControls(machine.mdGndFamily.ns);
        // Seeds reset only when another machine was the last one triggered. A pool voice is
        // seeded by its track's carrier generator instead (docs/SEQUENCER.md (Polyphonic voice pool) section 7).
        if(nsSeed) voice.mdNs.setState({nsSeed->first, nsSeed->second, 0});
        else if(voice.gndKind != uint8_t(MachineType::MdGndNsCandidate)) voice.mdNs.initSeeds();
        voice.mdNs.trigger();
    }
    bool Engine::renderGndNs(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    { return _voice.mdNs.setControls(_parameters.mdGndFamily.ns) && _voice.mdNs.processBlock(_voice.mdRawBlock); }
    bool Engine::preparedGndNs(const SourceVoice& _voice) const { return _voice.mdNs.prepared(); }

    // ---- GND-IM --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initGndIm(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double, const GndNsRawSourceCandidate::State* const)
    {
        if(!voice.mdIm().prepared()) voice.mdIm().prepare(m_sampleRate);
        voice.mdIm().setControls(machine.mdGndFamily.im);
        voice.mdIm().trigger();
    }
    bool Engine::renderGndIm(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    { return _voice.mdIm().setControls(_parameters.mdGndFamily.im) && _voice.mdIm().processBlock(_voice.mdRawBlock); }
    bool Engine::preparedGndIm(const SourceVoice& _voice) const { return _voice.mdIm().prepared(); }

    // ---- TRX-BD --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxBd(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Latched controls (noise level, osc-2 level, clip thresholds) are copied by trigger(). Noise seeds
        // reset when another machine was the last one triggered on this voice; a pool voice starts fresh.
        if(!voice.mdTrx().prepared()) voice.mdTrx().prepare(m_sampleRate);
        voice.mdTrx().setControls(pitchedTrxControls(machine.mdGndFamily.trxBd, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxBdCandidate)) voice.mdTrx().initSeeds();
        voice.mdTrx().trigger();
    }
    bool Engine::renderTrxBd(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrx().setControls(pitchedTrxControls(_parameters.mdGndFamily.trxBd, _voice.pitchRatio)) &&
               _voice.mdTrx().processBlock(trxTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxBd(const SourceVoice& _voice) const { return _voice.mdTrx().prepared(); }

    // ---- TRX-SD --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxSd(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change initialises the noise pair and resonator states; a trigger restarts phases, bump,
        // window and drive gain and keeps the tone level additive. A pool voice starts fresh.
        if(!voice.mdTrxSd().prepared()) voice.mdTrxSd().prepare(m_sampleRate);
        voice.mdTrxSd().setControls(pitchedTrxSdControls(machine.mdGndFamily.trxSd, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxSdCandidate)) voice.mdTrxSd().initSeeds();
        voice.mdTrxSd().trigger();
    }
    bool Engine::renderTrxSd(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxSd().setControls(pitchedTrxSdControls(_parameters.mdGndFamily.trxSd, _voice.pitchRatio)) &&
               _voice.mdTrxSd().processBlock(trxSdTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxSd(const SourceVoice& _voice) const { return _voice.mdTrxSd().prepared(); }

    // ---- TRX-XT --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxXt(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // The note sets the envelope to its DAMP start level (a retrigger restarts it, nothing is added); the
        // trigger restarts the three-block start sequence, the sweep and the phase. A machine change does nothing.
        if(!voice.mdTrxXt().prepared()) voice.mdTrxXt().prepare(m_sampleRate);
        voice.mdTrxXt().setControls(pitchedTrxXtControls(machine.mdGndFamily.trxXt, pitchRatio));
        voice.mdTrxXt().latchNote();
        voice.mdTrxXt().trigger();
    }
    bool Engine::renderTrxXt(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxXt().setControls(pitchedTrxXtControls(_parameters.mdGndFamily.trxXt, _voice.pitchRatio)) &&
               _voice.mdTrxXt().processBlock(trxXtTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxXt(const SourceVoice& _voice) const { return _voice.mdTrxXt().prepared(); }

    // ---- TRX-XC --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxXc(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As TRX-XT, with the congas' start sequence (fade, silence, one pulse); see docs/DSP-MD.md (TRX-XC (analogue-model conga) machine review).
        if(!voice.mdTrxXc().prepared() || voice.mdTrxXc().variant() != TrxXtCandidate::Variant::Xc)
            voice.mdTrxXc().prepare(m_sampleRate, TrxXtCandidate::Variant::Xc);
        voice.mdTrxXc().setControls(pitchedTrxXtControls(machine.mdGndFamily.trxXc, pitchRatio));
        voice.mdTrxXc().latchNote();
        voice.mdTrxXc().trigger();
    }
    bool Engine::renderTrxXc(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxXc().setControls(pitchedTrxXtControls(_parameters.mdGndFamily.trxXc, _voice.pitchRatio)) &&
               _voice.mdTrxXc().processBlock(trxXcTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxXc(const SourceVoice& _voice) const { return _voice.mdTrxXc().prepared(); }

    // ---- TRX-RS --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxRs(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change clears the envelope and starts the oscillator a quarter turn in; a trigger ADDS the level to what
        // is left, restarts the burst, the clipper slew and the resonator input history. A pool voice starts fresh.
        if(!voice.mdTrxRs().prepared()) voice.mdTrxRs().prepare(m_sampleRate);
        voice.mdTrxRs().setControls(pitchedTrxRsControls(machine.mdGndFamily.trxRs, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxRsCandidate)) voice.mdTrxRs().initSeeds();
        voice.mdTrxRs().trigger();
    }
    bool Engine::renderTrxRs(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxRs().setControls(pitchedTrxRsControls(_parameters.mdGndFamily.trxRs, _voice.pitchRatio)) &&
               _voice.mdTrxRs().processBlock(trxRsTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxRs(const SourceVoice& _voice) const { return _voice.mdTrxRs().prepared(); }

    // ---- TRX-B2 --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxB2(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change sets the impulse pair and the hold envelope and clears the sweep, gain state and phase; a trigger
        // latches the sweep, tick and click levels, restarts the attack and the hold, and keeps the phase and the gain state.
        // A pool voice starts fresh.
        if(!voice.mdTrxB2().prepared()) voice.mdTrxB2().prepare(m_sampleRate);
        voice.mdTrxB2().setControls(pitchedTrxB2Controls(machine.mdGndFamily.trxB2, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxB2Candidate)) voice.mdTrxB2().initSeeds();
        voice.mdTrxB2().trigger();
    }
    bool Engine::renderTrxB2(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxB2().setControls(pitchedTrxB2Controls(_parameters.mdGndFamily.trxB2, _voice.pitchRatio)) &&
               _voice.mdTrxB2().processBlock(trxB2Tables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxB2(const SourceVoice& _voice) const { return _voice.mdTrxB2().prepared(); }

    // ---- EFM (eight machines, one voice object keyed by EfmKind) ---------------------------------------------------------------------------------
    void Engine::initEfm(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change runs the machine's init (levels, the SD noise seed); a trigger restarts phases and levels as the
        // machine specifies (some add to the level that is left, some set it, RS keeps its high-pass state). A pool voice
        // starts fresh.
        const auto kind = efmKindOf(machine.machine);
        if(!voice.mdEfm().prepared()) voice.mdEfm().prepare(m_sampleRate);
        voice.mdEfm().setControls(kind, EfmLaws::pitched(kind, machine.mdGndFamily.efm[size_t(kind)], pitchRatio));
        if(voice.gndKind != uint8_t(machine.machine)) voice.mdEfm().init(kind);
        voice.mdEfm().trigger(kind);
    }
    bool Engine::renderEfm(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        const auto kind = efmKindOf(_parameters.machine);
        return _voice.mdEfm().setControls(kind, EfmLaws::pitched(kind, _parameters.mdGndFamily.efm[size_t(kind)], _voice.pitchRatio)) &&
               _voice.mdEfm().processBlock(kind, efmTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedEfm(const SourceVoice& _voice) const { return _voice.mdEfm().prepared(); }

    // ---- P-I-MA --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initPiMa(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change clears the pulse height, integrator and resonator and reseeds the noise (the only place the noise is
        // seeded); a trigger sets the pulse height and keeps everything else. A pool voice starts fresh. The machine has no
        // pitch: the semitone offset of a pooled voice does not apply.
        if(!voice.mdPiMa().prepared()) voice.mdPiMa().prepare(m_sampleRate);
        voice.mdPiMa().setControls(machine.mdGndFamily.piMa.raw);
        if(voice.gndKind != uint8_t(MachineType::MdPiMaCandidate)) voice.mdPiMa().init();
        voice.mdPiMa().trigger();
    }
    bool Engine::renderPiMa(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    { return _voice.mdPiMa().setControls(_parameters.mdGndFamily.piMa.raw) && _voice.mdPiMa().processBlock(_voice.mdRawBlock); }
    bool Engine::preparedPiMa(const SourceVoice& _voice) const { return _voice.mdPiMa().prepared(); }

    // ---- P-I-BD --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initPiBd(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // The CPU's control upload comes first; a machine change then runs the init (filters and resonators cleared, the line
        // pointers of the track set, DEC and DAMP overwritten until the CPU's next upload 12 blocks later) and a trigger
        // restarts only the exciter and the pitch envelope. The delay lines are the track's, or the pool voice's own
        // (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)). A pooled voice's pitch ratio scales PTCH.
        if(!voice.mdPiBd().prepared()) voice.mdPiBd().prepare(m_sampleRate);
        voice.mdPiBd().setControls(pitchedPiBdControls(machine.mdGndFamily.piBd, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdPiBdCandidate)) voice.mdPiBd().initMachine(_track);
        voice.mdPiBd().trigger();
    }
    bool Engine::renderPiBd(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track)
    {
        auto region = piRegion(_voice, _track);
        return _voice.mdPiBd().setControls(pitchedPiBdControls(_parameters.mdGndFamily.piBd, _voice.pitchRatio)) &&
               _voice.mdPiBd().processBlock(piBdTables(), region, _voice.mdRawBlock);
    }
    bool Engine::preparedPiBd(const SourceVoice& _voice) const { return _voice.mdPiBd().prepared(); }

    // ---- TRX-CH --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxCh(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change sets the level, the noise pair, the window offsets and the blocker's index; the note uploads the hold and gap
        // counters; a trigger ADDS 0.85 to the level, latches the oscillator gains and clears the filters. A pool voice starts fresh.
        if(!voice.mdTrxCh().prepared()) voice.mdTrxCh().prepare(m_sampleRate, TrxHatCandidate::Variant::Closed);
        voice.mdTrxCh().setControls(pitchedTrxHatControls(machine.mdGndFamily.trxCh, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxChCandidate)) voice.mdTrxCh().initSeeds();
        voice.mdTrxCh().latchNote();
        voice.mdTrxCh().trigger();
    }
    bool Engine::renderTrxCh(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxCh().setControls(pitchedTrxHatControls(_parameters.mdGndFamily.trxCh, _voice.pitchRatio)) &&
               _voice.mdTrxCh().processBlock(trxHatTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxCh(const SourceVoice& _voice) const { return _voice.mdTrxCh().prepared(); }

    // ---- TRX-OH --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxOh(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As TRX-CH (the same routine); the open hat's control laws give a longer tail and a longer linear fall.
        if(!voice.mdTrxOh().prepared() || voice.mdTrxOh().variant() != TrxHatCandidate::Variant::Open)
            voice.mdTrxOh().prepare(m_sampleRate, TrxHatCandidate::Variant::Open);
        voice.mdTrxOh().setControls(pitchedTrxHatControls(machine.mdGndFamily.trxOh, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxOhCandidate)) voice.mdTrxOh().initSeeds();
        voice.mdTrxOh().latchNote();
        voice.mdTrxOh().trigger();
    }
    bool Engine::renderTrxOh(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxOh().setControls(pitchedTrxHatControls(_parameters.mdGndFamily.trxOh, _voice.pitchRatio)) &&
               _voice.mdTrxOh().processBlock(trxHatTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxOh(const SourceVoice& _voice) const { return _voice.mdTrxOh().prepared(); }

    // ---- TRX-CP --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxCp(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change sets the noise pair and clears the filters; the note uploads all fourteen words (only with a note); the trigger
        // clears the envelope and arms the third and fourth bursts. A retrigger rings through the filters. A pool voice starts fresh.
        if(!voice.mdTrxCp().prepared()) voice.mdTrxCp().prepare(m_sampleRate);
        voice.mdTrxCp().setControls(pitchedTrxCpControls(machine.mdGndFamily.trxCp, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxCpCandidate)) voice.mdTrxCp().initSeeds();
        voice.mdTrxCp().latchNote();
        voice.mdTrxCp().trigger();
    }
    bool Engine::renderTrxCp(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxCp().setControls(pitchedTrxCpControls(_parameters.mdGndFamily.trxCp, _voice.pitchRatio)) &&
               _voice.mdTrxCp().processBlock(trxCpTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxCp(const SourceVoice& _voice) const { return _voice.mdTrxCp().prepared(); }

    // ---- TRX-CB --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxCb(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change clears the phases and the filters and sets the filter rows; the note uploads the bump with the other words; the trigger
        // ADDS to the envelope and starts the fade / silence / voice sequence. A pool voice starts fresh.
        if(!voice.mdTrxCb().prepared()) voice.mdTrxCb().prepare(m_sampleRate);
        voice.mdTrxCb().setControls(pitchedTrxCbControls(machine.mdGndFamily.trxCb, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxCbCandidate)) voice.mdTrxCb().initSeeds();
        voice.mdTrxCb().latchNote();
        voice.mdTrxCb().trigger();
    }
    bool Engine::renderTrxCb(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxCb().setControls(pitchedTrxCbControls(_parameters.mdGndFamily.trxCb, _voice.pitchRatio)) &&
               _voice.mdTrxCb().processBlock(trxCbTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxCb(const SourceVoice& _voice) const { return _voice.mdTrxCb().prepared(); }

    // ---- TRX-CY --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxCy(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change sets the path-A high-pass index and the path-B gain and clears the window offsets and the filters, but NOT the path levels or
        // the latched Q rows; the trigger ADDS to both levels and latches the Q row. A pool voice starts fresh.
        if(!voice.mdTrxCy().prepared()) voice.mdTrxCy().prepare(m_sampleRate);
        voice.mdTrxCy().setControls(pitchedTrxCyControls(machine.mdGndFamily.trxCy, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxCyCandidate)) voice.mdTrxCy().initSeeds();
        voice.mdTrxCy().latchNote();
        voice.mdTrxCy().trigger();
    }
    bool Engine::renderTrxCy(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxCy().setControls(pitchedTrxCyControls(_parameters.mdGndFamily.trxCy, _voice.pitchRatio)) &&
               _voice.mdTrxCy().processBlock(trxCyTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxCy(const SourceVoice& _voice) const { return _voice.mdTrxCy().prepared(); }

    // ---- TRX-MA --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxMa(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change sets the noise pair and the Q rows and clears the filters; the note uploads the block counters (and reopens the writer window); the trigger
        // sets the grain constants and clears the envelope. The grain state words are touched by neither. A pool voice starts fresh.
        if(!voice.mdTrxMa().prepared()) voice.mdTrxMa().prepare(m_sampleRate);
        voice.mdTrxMa().setControls(pitchedTrxMaControls(machine.mdGndFamily.trxMa, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxMaCandidate)) voice.mdTrxMa().initSeeds();
        voice.mdTrxMa().latchNote();
        voice.mdTrxMa().trigger();
    }
    bool Engine::renderTrxMa(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxMa().setControls(pitchedTrxMaControls(_parameters.mdGndFamily.trxMa, _voice.pitchRatio)) &&
               _voice.mdTrxMa().processBlock(trxMaTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxMa(const SourceVoice& _voice) const { return _voice.mdTrxMa().prepared(); }

    // ---- TRX-CL --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxCl(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change clears the envelope and the filter words but not the phases; the note uploads all eight words (only with a note); the trigger ADDS to the envelope
        // and restarts both phases. A pool voice starts fresh.
        if(!voice.mdTrxCl().prepared()) voice.mdTrxCl().prepare(m_sampleRate);
        voice.mdTrxCl().setControls(pitchedTrxClControls(machine.mdGndFamily.trxCl, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxClCandidate)) voice.mdTrxCl().initSeeds();
        voice.mdTrxCl().latchNote();
        voice.mdTrxCl().trigger();
    }
    bool Engine::renderTrxCl(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxCl().setControls(pitchedTrxClControls(_parameters.mdGndFamily.trxCl, _voice.pitchRatio)) &&
               _voice.mdTrxCl().processBlock(trxClTables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxCl(const SourceVoice& _voice) const { return _voice.mdTrxCl().prepared(); }

    // ---- the later P-I machines (MT, ML, SD, RC, CC, HH, RS: one object each, selected by withPiVoice) --------------------------------------------
    void Engine::initPiLater(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As P-I-BD for each machine: the CPU's control upload first, the machine-change init (words the init overwrites wait for
        // the CPU's next upload 12 blocks later; MT overwrites none), then the trigger. The delay lines and the Y:$20 scratch word
        // are the track's, or the pool voice's own (docs/DSP-MD.md (P-I (physical instrument) machine family, and the P-I-BD machine)). A pooled voice's pitch ratio scales the pitch words.
        withPiVoice(machine.machine, voice, machine, [&](auto tag, auto& machineObject, const auto& raw) {
            using M = typename decltype(tag)::type;
            if(!machineObject.prepared()) machineObject.prepare(m_sampleRate);
            machineObject.setControls(M::pitched(raw, pitchRatio));
            if(voice.gndKind != uint8_t(machine.machine))
            {
                carryClusterBEnvelope(voice, MachineType(voice.gndKind), machine.machine);
                machineObject.initMachine(_track);
            }
            machineObject.trigger();
            return true;
        });
    }
    bool Engine::renderPiLater(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track)
    {
        auto region = piRegion(_voice, _track);
        return withPiVoice(_parameters.machine, _voice, _parameters, [&](auto tag, auto& machineObject, const auto& raw) {
            using M = typename decltype(tag)::type;
            return machineObject.setControls(M::pitched(raw, _voice.pitchRatio)) &&
                   machineObject.processBlock(piTablesFor<M>(), region, _voice.mdRawBlock);
        });
    }
    bool Engine::preparedPiLater(const SourceVoice& _voice) const
    {
        // the idle gate of the later P-I machines (the old idle render checked prepared() inside its lambda, before setControls)
        switch(MachineType(_voice.gndKind))
        {
        case MachineType::MdPiMtCandidate: return _voice.mdPiMt().prepared();
        case MachineType::MdPiMlCandidate: return _voice.mdPiMl().prepared();
        case MachineType::MdPiSdCandidate: return _voice.mdPiSd().prepared();
        case MachineType::MdPiRcCandidate: return _voice.mdPiRc().prepared();
        case MachineType::MdPiCcCandidate: return _voice.mdPiCc().prepared();
        case MachineType::MdPiHhCandidate: return _voice.mdPiHh().prepared();
        case MachineType::MdPiRsCandidate: return _voice.mdPiRs().prepared();
        default: return false;
        }
    }

    // ---- INP (six machines, one object; the note path is syncInpVoice / triggerInp, no init branch) ----------------------------------------------
    bool Engine::renderInp(SourceVoice& _voice, const TrackParameters& _parameters, const size_t) { return processInpBlock(_voice, _parameters); }

    // ---- TRX-S2 --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initTrxS2(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Machine change seeds the noise generator and the dust level; the CPU re-uploads every control word whenever a knob moves, so the voice reads the live controls;
        // the trigger restarts the burst, the sweeps, the phases and the body gain but not the filters, the noise or the dust. A pool voice starts fresh.
        if(!voice.mdTrxS2().prepared()) voice.mdTrxS2().prepare(m_sampleRate);
        voice.mdTrxS2().setControls(pitchedTrxS2Controls(machine.mdGndFamily.trxS2, pitchRatio));
        if(voice.gndKind != uint8_t(MachineType::MdTrxS2Candidate)) voice.mdTrxS2().initSeeds();
        voice.mdTrxS2().trigger();
    }
    bool Engine::renderTrxS2(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdTrxS2().setControls(pitchedTrxS2Controls(_parameters.mdGndFamily.trxS2, _voice.pitchRatio)) &&
               _voice.mdTrxS2().processBlock(trxS2Tables(), _voice.mdRawBlock);
    }
    bool Engine::preparedTrxS2(const SourceVoice& _voice) const { return _voice.mdTrxS2().prepared(); }

    // ---- E12-BD --------------------------------------------------------------------------------------------------------------------------------
    void Engine::initE12Bd(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // The note's control upload comes first; a machine change then runs the init (only the descriptor index and four unused words: the position,
        // envelope, snap and retrigger words keep their values) and the trigger restarts the position, timer, gain and snap state and latches the
        // snap start, the start offset and the repeat count. A pool voice starts fresh. A trigger the table source cannot serve (a descriptor with no
        // sample) leaves the voice as it was.
        if(!voice.mdE12Bd().prepared()) voice.mdE12Bd().prepare(m_sampleRate);
        voice.mdE12Bd().setControls(pitchedE12BdControls(machine.mdGndFamily.e12Bd.raw, pitchRatio));
        if(voice.gndKind != uint8_t(machine.machine)) voice.mdE12Bd().init();
        voice.mdE12Bd().trigger(e12Tables());
    }
    bool Engine::renderE12Bd(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdE12Bd().setControls(pitchedE12BdControls(_parameters.mdGndFamily.e12Bd.raw, _voice.pitchRatio)) &&
               _voice.mdE12Bd().processBlock(e12Tables(), _voice.mdRawBlock);
    }
    bool Engine::preparedE12Bd(const SourceVoice& _voice) const { return _voice.mdE12Bd().prepared(); }

    // ---- the single-sample E12 machines ----------------------------------------------------------------------------------------------------------
    void Engine::initE12Single(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As E12-BD, for the single-sample render: the init sets the descriptor index and clears four filter words, the trigger restarts position,
        // timer and count, sets the envelope to full scale and latches the start offset and the repeat count; the filter keeps ringing across notes.
        const auto kind = e12KindOf(machine.machine);
        if(!voice.mdE12Single().prepared()) voice.mdE12Single().prepare(m_sampleRate);
        voice.mdE12Single().setControls(pitchedE12SingleControls(machine.mdGndFamily.e12Single[e12SingleSlot(kind)].raw, pitchRatio));
        if(voice.gndKind != uint8_t(machine.machine)) voice.mdE12Single().init(kind);
        voice.mdE12Single().trigger(e12Tables());
    }
    bool Engine::renderE12Single(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdE12Single().setControls(pitchedE12SingleControls(_parameters.mdGndFamily.e12Single[e12SingleSlot(e12KindOf(_parameters.machine))].raw, _voice.pitchRatio)) &&
               _voice.mdE12Single().processBlock(e12Tables(), _voice.mdRawBlock);
    }
    bool Engine::preparedE12Single(const SourceVoice& _voice) const { return _voice.mdE12Single().prepared(); }

    // ---- the pair E12 machines -------------------------------------------------------------------------------------------------------------------
    void Engine::initE12Pair(SourceVoice& voice, const TrackParameters& machine, const size_t, const float, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As the single-sample machines, for the pair render: the init clears the four filter words (nothing else), the trigger reads the machine's two
        // fixed descriptors, restarts position, timer and count, sets the envelope to full scale and latches the start offset and the repeat count.
        const auto kind = e12KindOf(machine.machine);
        if(!voice.mdE12Pair().prepared()) voice.mdE12Pair().prepare(m_sampleRate);
        voice.mdE12Pair().setControls(pitchedE12PairControls(machine.mdGndFamily.e12Pair[e12PairSlot(kind)].raw, pitchRatio));
        if(voice.gndKind != uint8_t(machine.machine)) voice.mdE12Pair().init();
        voice.mdE12Pair().trigger(kind, e12Tables());
    }
    bool Engine::renderE12Pair(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return _voice.mdE12Pair().setControls(pitchedE12PairControls(_parameters.mdGndFamily.e12Pair[e12PairSlot(e12KindOf(_parameters.machine))].raw, _voice.pitchRatio)) &&
               _voice.mdE12Pair().processBlock(e12KindOf(_parameters.machine), e12Tables(), _voice.mdRawBlock);
    }
    bool Engine::preparedE12Pair(const SourceVoice& _voice) const { return _voice.mdE12Pair().prepared(); }

    // ---- the sample player and the RAM recorder (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)) -----------------------------------------------------------------------
    void Engine::initSample(SourceVoice& voice, const TrackParameters& machine, const size_t track, const float, const double, const GndNsRawSourceCandidate::State* const)
    {
        // The dispatcher's sequence: init when the machine changed, then trigger (the render follows every block).
        const auto& sp = machine.mdGndFamily.mdSample;
        if(!voice.mdSample().prepared()) voice.mdSample().prepare();
        // Sample / Slice modulation (docs/MIXER.md (Modulators) section 0): the track's modulators were sampled at this trig's service (the voice starts after it, the note
        // latch); the player turns them into whole steps and latches the result for the voice's life. Zero travel = the track's own source and slice (bit-exact).
        voice.smpSource = 0; voice.smpSliceShift = 0;
        if(m_liveMode && track < m_trackCount)
        {
            const int32_t sampleSteps = MdSampleSystem::travelSteps(m_liveClock.travel(unsigned(track), MdControlPass::sampleParam));
            if(sampleSteps != 0) voice.smpSource = m_mdSample.shiftSource(sp.source, sampleSteps);
            voice.smpSliceShift = MdSampleSystem::travelSteps(m_liveClock.travel(unsigned(track), MdControlPass::sliceParam));
        }
        const uint32_t played = voice.smpSource != 0 ? voice.smpSource : sp.source;
        if(track < m_trackCount) m_playedSource[track] = played;
        if(voice.gndKind != uint8_t(MachineType::MdSamplePlayerCandidate))
            voice.mdSample().init(played >= MdSampleBank::ramFlag ? int32_t(0x20 + played - MdSampleBank::ramFlag - 1) : int32_t(played > 0 ? played - 1 : 0));
        MdSampleSource src;
        if(!m_mdSample.playerSource(sp, src, voice.smpSource)) src = MdSampleSource{};
        voice.mdSample().trigger(src);
    }
    bool Engine::renderSample(SourceVoice& _voice, const TrackParameters& _parameters, const size_t) { return processMdSample(_voice, _parameters); }
    bool Engine::preparedSample(const SourceVoice& _voice) const { return _voice.mdSample().prepared(); }
    void Engine::initRecorder(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float, const double, const GndNsRawSourceCandidate::State* const)
    {
        // Only the track's monophonic voice records (a pooled voice would run the same recorder twice).
        if(static_cast<SourceVoice*>(&m_voices[_track]) == &voice)
            m_mdSample.triggerRecorder(_track, machine.mdGndFamily.mdSample, voice.gndKind != uint8_t(MachineType::MdRamRecorderCandidate));
    }
    bool Engine::renderRecorder(SourceVoice& _voice, const TrackParameters& _parameters, const size_t) { return processMdRecorder(_voice, _parameters); }
    bool Engine::preparedRecorder(const SourceVoice&) const { return true; }   // the recorder's idle gate had no prepared() check

    // ---- the Monomachine machines (22, one object keyed by MmMachineCandidate::Kind) ---------------------------------------------------------------
    void Engine::initMm(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Monomachine machine (docs/MACHINES.md (Monomachine machines on the MM tracks)): a machine change re-inits the record and the (provisional) chain; every note restarts the
        // machine's own trigger and the amplifier envelope. A pool voice starts fresh; its pitch ratio transposes the note.
        readyMm(voice, machine, _track);
        voice.mdMm().setControls(machine.mdGndFamily.mm, pitchRatio);
        // A lock moves its words at the trig and the next trig moves them back, both at once (docs/MACHINES.md (Monomachine page locks)).
        voice.mdMm().settleWords(m_mmLockedWords[_track] | m_mmRestoreWords[_track]); m_mmRestoreWords[_track] = 0;
        voice.mdMm().setTempo(double(m_liveTempoScalar) / 24.0);   // the tempo words of the track block: hold unit, delay sync, glide rate
        voice.mdMm().trigger(int(std::lround(clamp(_velocity, 0.0f, 1.0f) * 127.0f)), m_mmLegatoHint, m_mmTrigMask, m_patternWindow);
    }
    // The voice as the track's machine: prepared, and started afresh when the machine changed.
    void Engine::readyMm(SourceVoice& voice, const TrackParameters& machine, const size_t _track)
    {
        if(!voice.mdMm().prepared()) voice.mdMm().prepare(m_sampleRate, m_mmTables);
        if(voice.gndKind != uint8_t(machine.machine) || voice.mdMm().kind() != mmKindOf(machine.machine))
        {
            voice.mdMm().init(mmKindOf(machine.machine));
            if(MmMachineCandidate::isFx(mmKindOf(machine.machine)) && _track < m_trackCount && &voice == &m_voices[_track])
                std::fill_n(m_mmFxRam.begin() + std::ptrdiff_t(_track * MmMachineCandidate::fxRamWords), MmMachineCandidate::fxRamWords, 0);
            if(_track < m_trackCount && &voice == &m_voices[_track])   // a machine change starts the track's delay lines empty
                std::fill_n(m_mmDelayTracks.begin() + std::ptrdiff_t(_track * MmMachineCandidate::delayRamWords), MmMachineCandidate::delayRamWords, 0);
        }
    }
    // The Monomachine machines whose track is silent run all the same, from the kit on (MmMachineCandidate::idle).
    void Engine::idleMm()
    {
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            const auto& machine = m_runtimeTracks[track];
            auto& voice = m_voices[track];
            if(!isMmMachine(machine.machine) || !m_liveBlockTrack[track] || m_polyVoices[track] > 1 || voice.active) continue;
            ensureCell(voice, machineHooks(machine.machine));
            readyMm(voice, machine, track);
            voice.gndKind = uint8_t(machine.machine);
            auto& mm = voice.mdMm();
            if(MmMachineCandidate::isFx(mm.kind()))
            {
                mm.setFxMemory(m_mmFxRam.data() + track * MmMachineCandidate::fxRamWords);
                mmFxInput(voice, track);
            }
            mm.setNeighbourPitch(mmNeighbourPitch(track));
            if(mm.setControls(machine.mdGndFamily.mm, mm.pitchRatio())) mm.idle(m_mmTables);
        }
    }
    // The original hands a track's pitch to the next one on its processor (tracks 1 to 3, 4 to 6). From 3 to 4 is our reading of the manual's
    // "previous channel"; track 1 has none.
    int32_t Engine::mmNeighbourPitch(const size_t _track) const
    {
        if(_track == 0 || _track >= m_trackCount || !isMmMachine(m_runtimeTracks[_track - 1].machine)) return 0;
        const auto& before = m_voices[_track - 1];
        return before.holdsMm() ? before.mdMm().sharedPitch() : 0;
    }
    bool Engine::renderMm(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track)
    {
        // The note has died away (the amplifier envelope fell and the last block was silent): the voice is free.
        if(!_voice.mdMm().sounding()) return false;
        const bool fxMachine = MmMachineCandidate::isFx(_voice.mdMm().kind());
        if(fxMachine)
        {
            // FX machines are monophonic: the track's voice owns the delay memory and hears its bus; a pool voice of the track has neither
            const bool own = _track < m_trackCount && &_voice == &m_voices[_track];
            _voice.mdMm().setFxMemory(own ? m_mmFxRam.data() + _track * MmMachineCandidate::fxRamWords : nullptr);
            if(own) mmFxInput(_voice, _track); else _voice.mdMm().setFxInput(nullptr, nullptr);
        }
        _voice.mdMm().setDelayMemory(mmDelayMemory(_voice, _track));
        _voice.mdMm().setNeighbourPitch(mmNeighbourPitch(_track));
        const bool ok = _voice.mdMm().setControls(_parameters.mdGndFamily.mm, _voice.pitchRatio) && _voice.mdMm().processBlock(m_mmTables, _voice.mdRawBlock);
        _voice.mdStereoBlock[0] = _voice.mdMm().stereoLeft();
        _voice.mdStereoBlock[1] = _voice.mdMm().stereoRight();
        return ok;
    }
    bool Engine::preparedMm(const SourceVoice& _voice) const { return _voice.mdMm().prepared(); }

    namespace
    {
        // One render of an own-poly-machine cell (MiMmVoice<S>) by the voice's pool stage (SourceVoice::poolStage; docs/POLYPHONY-AUDIT-2026-10-31.md section 8):
        // 0 the whole cell (the monophonic render and the pool as it was), 1 the source alone (Para), 2 the source and the per-voice chain stages (Poly).
        // `raw` is the machine's own knob page, `chain` the track's Monomachine page. false = the voice ends.
        template<class Cell, class RawPage>
        bool renderOwnCell(Cell& cell, const MmSharedTables& tables, Engine::SourceVoice& voice, const RawPage& raw, const MmMachineCandidate::Raw& chain)
        {
            switch(voice.poolStage)
            {
            case 1: return cell.setSourceControls(raw, voice.pitchRatio) && cell.renderSourceBlock(voice.mdRawBlock);
            case 2:
                if(!cell.setControls(raw, chain, voice.pitchRatio) || !cell.processVoiceBlock(tables, voice.mdStereoBlock[0], voice.mdStereoBlock[1])) return false;
                voice.mdRawBlock.fill(0.0f);
                return true;
            default:
                if(!cell.setControls(raw, chain, voice.pitchRatio) || !cell.processBlock(tables, voice.mdRawBlock)) return false;
                voice.mdStereoBlock[0] = cell.stereoLeft();
                voice.mdStereoBlock[1] = cell.stereoRight();
                return true;
            }
        }
    }

    // ---- MI-VA (docs/DSP-MD.md (MI-VA: the Plaits virtual analog engine as a machine)) --------------------------------------------------------------------------------------------------------------
    void Engine::initMiVa(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // Plaits virtual analog engine through the Monomachine track chain (MiMmVoice, fnaMiMmVoice.h): a machine change re-inits the oscillators, the envelope and the chain; a
        // trigger restarts the AD envelope and the chain's amplifier envelope and keeps the oscillator phases (free running). The controls are live, so a knob change is heard at once.
        // A pool voice starts fresh; its pitch ratio transposes the note.
        if(!voice.mdMiVa().prepared()) voice.mdMiVa().prepare(m_sampleRate, m_mmTables);
        voice.mdMiVa().setControls(machine.mdGndFamily.miVa, machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdMiVaCandidate)) voice.mdMiVa().init();
        voice.mdMiVa().setTempo(double(m_liveTempoScalar) / 24.0);
        voice.mdMiVa().trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
        (void)_track;
    }
    bool Engine::renderMiVa(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return renderOwnCell(_voice.mdMiVa(), m_mmTables, _voice, _parameters.mdGndFamily.miVa, _parameters.mdGndFamily.mm);
    }
    bool Engine::preparedMiVa(const SourceVoice& _voice) const { return _voice.mdMiVa().prepared(); }

    // ---- The Plaits noise, physical-modelling and drum machines (ids 141..147, fnaMiPlaits.h): one template, seven rows ---------------------------------------------------------------
    template<class C>
    void Engine::initMiPlaits(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As MI-VA: the Plaits engine feeds the Monomachine track chain (MiMmVoice). A machine change re-inits the engine, the envelope and the chain; a trigger sends
        // the rising edge with the velocity as the accent and restarts the chain's amplifier envelope. A pool voice starts fresh.
        auto& object = voice.state<MiMmVoice<C>>();
        if(!object.prepared()) object.prepare(m_sampleRate, m_mmTables);
        object.setControls(machine.mdGndFamily.miPerc[C::kind], machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(machine.machine)) object.init();
        object.setTempo(double(m_liveTempoScalar) / 24.0);
        object.trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    template<class C>
    bool Engine::renderMiPlaits(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return renderOwnCell(_voice.state<MiMmVoice<C>>(), m_mmTables, _voice, _parameters.mdGndFamily.miPerc[C::kind], _parameters.mdGndFamily.mm);
    }
    template<class C>
    bool Engine::preparedMiPlaits(const SourceVoice& _voice) const { return _voice.state<MiMmVoice<C>>().prepared(); }
    // ---- Rings and Elements physical-model machines (ids 150..155, fnaMiPhys.h) through the Monomachine track chain (MiMmVoice) ------------------------------------------------------------------
    namespace
    {
        // The track keeps one knob page for the six physical-model machines. An untouched page (the Resonator's defaults, TrackParameters' initial value) means "this machine's own defaults".
        template<miphys::Kind K> miphys::PhysSource::Raw physPage(const miphys::PhysSource::Raw& stored)
        { return stored == miphys::PhysSource::defaultControls() ? miphys::PhysSource::defaultControls(K) : stored; }
    }
    template<miphys::Kind K> void Engine::initPhys(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As MI-VA: a machine change restarts the source and the chain; a note takes a slot of the engine's pool (a free one, else the least recently used) and strikes it.
        auto& v = voice.mdPhys();
        if(!v.prepared()) { v.prepare(m_sampleRate, m_mmTables); }
        v.source().attach(&m_physPool);
        v.source().setKind(K);
        v.setControls(physPage<K>(machine.mdGndFamily.phys), machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(machine.machine)) v.init();
        v.setTempo(double(m_liveTempoScalar) / 24.0);
        v.trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    template<miphys::Kind K> bool Engine::renderPhys(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        auto& v = _voice.mdPhys();
        v.source().setKind(K);
        return renderOwnCell(v, m_mmTables, _voice, physPage<K>(_parameters.mdGndFamily.phys), _parameters.mdGndFamily.mm);
    }
    template<miphys::Kind K> bool Engine::preparedPhys(const SourceVoice& _voice) const { return _voice.mdPhys().prepared(); }
    // ---- the Plaits synth machines, ABI ids 129..139 (fnaMiPlaitsSynth.h; MiMmVoice: the source runs through the Monomachine track chain) ----------------------------------------------
    template<class S> void Engine::initMiSynth(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // As MI-VA: a machine change re-inits the engine and the chain; a trigger restarts the AD envelope and the chain's amplifier envelope and keeps the oscillator phases.
        auto& cell = voice.template mdMiSynth<S>();
        if(!cell.prepared()) cell.prepare(m_sampleRate, m_mmTables);
        cell.setControls(machine.mdGndFamily.miSynth[miSynthSlot(machine.machine)], machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(machine.machine)) cell.init();
        cell.setTempo(double(m_liveTempoScalar) / 24.0);
        cell.trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    template<class S> bool Engine::renderMiSynth(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return renderOwnCell(_voice.template mdMiSynth<S>(), m_mmTables, _voice, _parameters.mdGndFamily.miSynth[miSynthSlot(_parameters.machine)], _parameters.mdGndFamily.mm);
    }
    template<class S> bool Engine::preparedMiSynth(const SourceVoice& _voice) const { return _voice.template mdMiSynth<S>().prepared(); }

    // ---- every Faust machine (the Faust block 112, 115..125: engine/machines/<key>.dsp through fnaFaustMachine.h; one hook set per slot) ----------------
    template<size_t Slot> void Engine::initFaust(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // A machine change clears the recursions (instanceClear); a note raises the .dsp's trigger for the next block and sets its velocity; the controls are live.
        // A pool voice starts fresh; its pitch ratio moves the first knob (the slot's note law).
        auto& m = voice.template state<FaustMachine<Slot>>();
        if(!m.prepared()) m.prepare(m_sampleRate);
        m.setControls(machine.mdGndFamily.faust[Slot], pitchRatio);
        if(voice.gndKind != uint8_t(fausttable::slots[Slot].id - 2)) m.init();
        m.trigger(clamp(_velocity, 0.0f, 1.0f));
    }
    template<size_t Slot> bool Engine::renderFaust(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        auto& m = _voice.template state<FaustMachine<Slot>>();
        if(!m.sounding()) return false;   // the envelope is down: the voice is free (the pool ends it)
        return m.setControls(_parameters.mdGndFamily.faust[Slot], _voice.pitchRatio) && m.processBlock(_voice.mdRawBlock);
    }
    template<size_t Slot> bool Engine::preparedFaust(const SourceVoice& _voice) const { return _voice.template state<FaustMachine<Slot>>().prepared(); }
    // ---- CIRCUIT (id 113, a small analog circuit solved at audio rate: engine/fnaCircuit.h) -------------------------------------------------------------
    void Engine::initCircuit(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // A machine change discharges the circuit; a note closes the switch in the next block and keeps the charge of a circuit that is still ringing.
        if(!voice.mdCircuit().prepared()) voice.mdCircuit().prepare(m_sampleRate);
        voice.mdCircuit().setControls(machine.mdGndFamily.circuit, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdCircuitCandidate)) voice.mdCircuit().init();
        voice.mdCircuit().trigger(clamp(_velocity, 0.0f, 1.0f));
    }
    bool Engine::renderCircuit(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        if(!_voice.mdCircuit().sounding()) return false;   // the circuit is down below -100 dBFS: the voice is free (the pool ends it)
        if(!_voice.mdCircuit().setControls(_parameters.mdGndFamily.circuit, _voice.pitchRatio) || !_voice.mdCircuit().processBlock(_voice.mdRawBlock)) return false;
        if(_voice.mdCircuit().stereo()) _voice.mdStereoBlock[1] = _voice.mdCircuit().right();   // P12c: the right channel rides the voice's stereo block
        return true;
    }
    bool Engine::preparedCircuit(const SourceVoice& _voice) const { return _voice.mdCircuit().prepared(); }
    void Engine::holdCircuit(SourceVoice& _voice) { _voice.mdCircuit().hold(); }
    bool Engine::circuitStereo(const size_t track) const
    {
        const auto& p = m_runtimeTracks[track];
        return p.machine == MachineType::MdCircuitCandidate && CircuitCandidate::stereoOf(p.mdGndFamily.circuit);
    }
    bool Engine::noteOffCircuit(SourceVoice& _voice) { return _voice.mdCircuit().noteOff(); }
    // ---- VA-2 (id 192, our own ladder-filter virtual analog: engine/fnaVa2.h) through the Monomachine track chain (MiMmVoice, fnaMiMmVoice.h) -------------
    void Engine::initVa2(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // A machine change restarts the voice and the chain cold (the voice's fixed seed: deterministic); a note restarts the voice's envelopes and the chain's
        // amplifier envelope (the oscillators restart only from silence). The track's Monomachine page (AMP, FLT, EFX, LFOs) is the chain. A pool voice starts fresh.
        if(!voice.mdVa2().prepared()) voice.mdVa2().prepare(m_sampleRate, m_mmTables);
        voice.mdVa2().setControls(machine.mdGndFamily.va2, machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdVa2Candidate)) voice.mdVa2().init();
        voice.mdVa2().setTempo(double(m_liveTempoScalar) / 24.0);
        voice.mdVa2().trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    bool Engine::renderVa2(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return renderOwnCell(_voice.mdVa2(), m_mmTables, _voice, _parameters.mdGndFamily.va2, _parameters.mdGndFamily.mm);
    }
    bool Engine::preparedVa2(const SourceVoice& _voice) const { return _voice.mdVa2().prepared(); }
    // ---- PARTIALS (id 114, our own additive synthesiser: engine/fnaPartials.h) through the Monomachine track chain (MiMmVoice, fnaMiMmVoice.h) ------------
    void Engine::initPartials(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // A machine change restarts every partial at phase 0, silent (deterministic); a note keeps the partials running (no click) and restarts their own
        // decay (DCY) and the chain's amplifier envelope. The track's Monomachine page (AMP, FLT, EFX, LFOs) is the chain. A pool voice starts fresh.
        if(!voice.mdPartials().prepared()) voice.mdPartials().prepare(m_sampleRate, m_mmTables);
        voice.mdPartials().setControls(machine.mdGndFamily.partials, machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdPartialsCandidate))
        {
            // A fresh voice drifts on its own: the seed follows the pool's note serial and the track, so the notes of a chord are never in step (DRFT, fnaPartials.h).
            voice.mdPartials().source().setDriftSeed(uint32_t(m_poolSerial) * 0x9e3779b1u + uint32_t(_track) * 0x85ebca6bu + 1u);
            voice.mdPartials().init();
        }
        voice.mdPartials().setTempo(double(m_liveTempoScalar) / 24.0);
        voice.mdPartials().trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    bool Engine::renderPartials(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        // The modulation route of its knobs: a Mod slot, an MM LFO or an assignment that targets the Monomachine SYN word 24 + i (the track's chain moves it;
        // the silent GND-GND stage behind the source ignores it) adds its amount to knob i: (published - smoothed) in knob << 16 units, one 14-bit word
        // step = 1/128 knob. Read after the chain's last pass (one 32-frame block late), no allocation.
        PartialsCandidate::Raw raw = _parameters.mdGndFamily.partials;
        const auto& control = _voice.mdPartials().chain().control();
        for(size_t i = 0; i < PartialsCandidate::parameterCount; ++i)
        {
            const int w = mmcpu::pageWords + int(i);
            const int32_t amount = control.word(w) - control.smoothed(w);
            if(amount != 0) raw.words[i] = uint16_t(std::clamp<int64_t>(int64_t(raw.words[i]) + ((int64_t(amount) * 128) >> 16), 0, int64_t(PartialsCandidate::maxWord)));
        }
        return renderOwnCell(_voice.mdPartials(), m_mmTables, _voice, raw, _parameters.mdGndFamily.mm);
    }
    bool Engine::preparedPartials(const SourceVoice& _voice) const { return _voice.mdPartials().prepared(); }
    // ---- CHAOS (id 127, a strange attractor at audio rate: engine/fnaChaosVoice.h on the attractor core, fnaAttractor.h) through the Monomachine track chain (MiMmVoice, fnaMiMmVoice.h) ---------
    void Engine::initChaos(SourceVoice& voice, const TrackParameters& machine, const size_t, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // A note restarts the attractor at its Character point's own state on the orbit (the same knobs give the same hit); a machine change restarts silent. The track's
        // Monomachine page (AMP, FLT, EFX, LFOs) is the chain. A pool voice starts fresh.
        if(!voice.mdChaos().prepared()) voice.mdChaos().prepare(m_sampleRate, m_mmTables);
        voice.mdChaos().setControls(machine.mdGndFamily.chaos, machine.mdGndFamily.mm, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdChaosCandidate)) voice.mdChaos().init();
        voice.mdChaos().setTempo(double(m_liveTempoScalar) / 24.0);
        voice.mdChaos().trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    bool Engine::renderChaos(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        // The modulation route of its knobs (as PARTIALS): a Mod slot, an MM LFO or an assignment that targets the Monomachine SYN word 24 + i adds its amount to knob i.
        ChaosCandidate::Raw raw = _parameters.mdGndFamily.chaos;
        const auto& control = _voice.mdChaos().chain().control();
        for(size_t i = 0; i < ChaosCandidate::parameterCount; ++i)
        {
            const int w = mmcpu::pageWords + int(i);
            const int32_t amount = control.word(w) - control.smoothed(w);
            if(amount != 0) raw.words[i] = uint16_t(std::clamp<int64_t>(int64_t(raw.words[i]) + ((int64_t(amount) * 128) >> 16), 0, int64_t(ChaosCandidate::maxWord)));
        }
        return renderOwnCell(_voice.mdChaos(), m_mmTables, _voice, raw, _parameters.mdGndFamily.mm);
    }
    bool Engine::preparedChaos(const SourceVoice& _voice) const { return _voice.mdChaos().prepared(); }

    // ---- MULTI and WAVE (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)); own engines, trimmed to the internal level) --------------------------------------------------
    void Engine::initMulti(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // The multi-sample machine (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25))): a note picks its zone from the track's plan (key = 60 + the pitch ratio's semitones,
        // velocity, round robin) and starts from the zone's start offset. A pool voice starts fresh; its pitch ratio is the played key.
        if(!voice.mdMulti().prepared()) voice.mdMulti().prepare(m_sampleRate);
        voice.mdMulti().setControls(machine.mdGndFamily.multi, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdMultiCandidate)) voice.mdMulti().init();
        voice.mdMulti().setStreams(m_streams);
        voice.mdMulti().trigger(_track < maxTrackCount ? m_multiPlans[_track] : nullptr, clamp(_velocity, 0.0f, 1.0f));
    }
    bool Engine::renderMulti(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        const bool ok = _voice.mdMulti().setControls(_parameters.mdGndFamily.multi, _voice.pitchRatio) && _voice.mdMulti().processBlock(_voice.mdRawBlock);
        if(ok) ownEngineTrim(_voice.mdRawBlock);
        return ok;
    }
    bool Engine::preparedMulti(const SourceVoice& _voice) const { return _voice.mdMulti().prepared(); }
    void Engine::initWave(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    {
        // The wavetable machine (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 7): the track's plan holds the table; the note's key moves the pitch.
        if(!voice.mdWave().prepared()) voice.mdWave().prepare(m_sampleRate);
        voice.mdWave().setControls(machine.mdGndFamily.wave, pitchRatio);
        if(voice.gndKind != uint8_t(MachineType::MdWaveCandidate)) voice.mdWave().init();
        voice.mdWave().trigger(_track < maxTrackCount ? m_multiPlans[_track] : nullptr, clamp(_velocity, 0.0f, 1.0f));
    }
    bool Engine::renderWave(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        const bool ok = _voice.mdWave().setControls(_parameters.mdGndFamily.wave, _voice.pitchRatio) && _voice.mdWave().processBlock(_voice.mdRawBlock);
        if(ok) ownEngineTrim(_voice.mdRawBlock);
        return ok;
    }
    bool Engine::preparedWave(const SourceVoice& _voice) const { return _voice.mdWave().prepared(); }

    // ---- GR-SMP and GR-WAVE (docs/MACHINES.md (Mutable Instruments machines, granular, effects and MIDI generators) section 3): a grain cloud over the track's instrument plan as a MiMmSource (fnaMiMmVoice.h):
    // the cloud runs through the Monomachine track chain, so the chain's page controls (AMP, FLT, EFX, LFOs) apply to it; own engine at the internal level ---
    void Engine::initGranular(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const bool wave)
    {
        if(!voice.mdGranular().prepared()) voice.mdGranular().prepare(m_sampleRate, m_mmTables);
        voice.mdGranular().setControls(machine.mdGndFamily.granular, machine.mdGndFamily.mm, pitchRatio);
        if(!isGranularMachine(MachineType(voice.gndKind))) voice.mdGranular().init();
        const int key = 60 + int(std::lround(pitchRatio == 1.0 ? 0.0 : 12.0 * std::log2(pitchRatio)));
        voice.mdGranular().source().arm(_track < maxTrackCount ? m_multiPlans[_track] : nullptr, wave, wave ? 60 : key);
        voice.mdGranular().setTempo(double(m_liveTempoScalar) / 24.0);
        voice.mdGranular().trigger(clamp(_velocity, 0.0f, 1.0f), m_mmLegatoHint, m_mmTrigMask);
    }
    void Engine::initGrSmp(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    { initGranular(voice, machine, _track, _velocity, pitchRatio, false); }
    void Engine::initGrWave(SourceVoice& voice, const TrackParameters& machine, const size_t _track, const float _velocity, const double pitchRatio, const GndNsRawSourceCandidate::State* const)
    { initGranular(voice, machine, _track, _velocity, pitchRatio, true); }
    bool Engine::renderGrSmp(SourceVoice& _voice, const TrackParameters& _parameters, const size_t)
    {
        return renderOwnCell(_voice.mdGranular(), m_mmTables, _voice, _parameters.mdGndFamily.granular, _parameters.mdGndFamily.mm);
    }
    bool Engine::renderGrWave(SourceVoice& _voice, const TrackParameters& _parameters, const size_t _track) { return renderGrSmp(_voice, _parameters, _track); }
    bool Engine::preparedGrSmp(const SourceVoice& _voice) const { return _voice.mdGranular().prepared(); }
    bool Engine::preparedGrWave(const SourceVoice& _voice) const { return _voice.mdGranular().prepared(); }


    // ---- the word hooks: a lock's or a control machine's effective word (0..16383) into the machine's raw controls (the former Engine::applyMachineWord switch) ----
    bool Engine::wordGndNs(TrackParameters& parameters, const size_t index, const uint32_t word)
    { return index == 0 && GndNsRawSourceCandidate::fromEffectiveWord(word, parameters.mdGndFamily.ns); }
    bool Engine::wordGndIm(TrackParameters& parameters, const size_t index, const uint32_t word)
    {
        // Each position maps independently through its own law; the other three keep their nominal knobs.
        if(index >= 4) return false;
        GndImRawSourceCandidate::EffectiveWords words{};
        for(size_t i = 0; i < 4; ++i) words[i] = uint32_t(parameters.mdMachineKnobs.values[i]) * 128u;
        words[index] = word;
        GndImRawSourceCandidate::Raw mapped;
        if(!GndImRawSourceCandidate::fromEffectiveWords(words, mapped)) return false;
        auto& im = parameters.mdGndFamily.im;
        switch(index)
        {
        case 0: im.up = mapped.up; break;
        case 1: im.upValue = mapped.upValue; break;
        case 2: im.down = mapped.down; break;
        default: im.downValue = mapped.downValue; break;
        }
        return true;
    }
    bool Engine::wordSample(TrackParameters& parameters, const size_t index, const uint32_t word)
    { auto& s = parameters.mdGndFamily.mdSample; s.words[index] = uint16_t(word); s.wordMask |= uint8_t(1u << index); return true; }
    bool Engine::wordRecorder(TrackParameters& parameters, const size_t index, const uint32_t word)
    { auto& s = parameters.mdGndFamily.mdSample; s.recorderWords[index] = uint16_t(word); s.recorderWordMask |= uint8_t(1u << index); return true; }
    bool Engine::wordTrxBd(TrackParameters& p, const size_t index, const uint32_t word) { return TrxBdCandidate::setWord(p.mdGndFamily.trxBd, index, word); }
    bool Engine::wordTrxSd(TrackParameters& p, const size_t index, const uint32_t word) { return TrxSdCandidate::setWord(p.mdGndFamily.trxSd, index, word, trxSdTables().clipCurve); }
    bool Engine::wordTrxXt(TrackParameters& p, const size_t index, const uint32_t word) { return TrxXtCandidate::setWord(p.mdGndFamily.trxXt, index, word); }
    bool Engine::wordTrxXc(TrackParameters& p, const size_t index, const uint32_t word) { return TrxXtCandidate::setWord(p.mdGndFamily.trxXc, index, word, TrxXtCandidate::Variant::Xc); }
    bool Engine::wordTrxRs(TrackParameters& p, const size_t index, const uint32_t word) { return TrxRsCandidate::setWord(p.mdGndFamily.trxRs, index, word); }
    bool Engine::wordTrxB2(TrackParameters& p, const size_t index, const uint32_t word) { return TrxB2Candidate::setWord(p.mdGndFamily.trxB2, index, word, trxB2Tables().hold); }
    bool Engine::wordEfm(TrackParameters& p, const size_t index, const uint32_t word)
    { const auto kind = efmKindOf(p.machine); return EfmLaws::setWord(kind, p.mdGndFamily.efm[size_t(kind)], index, word); }
    bool Engine::wordPiMa(TrackParameters& p, const size_t index, const uint32_t word) { return PiMaCandidate::setWord(p.mdGndFamily.piMa, index, word, piMaTables()); }
    bool Engine::wordPiBd(TrackParameters& p, const size_t index, const uint32_t word) { return PiBdCandidate::setWord(p.mdGndFamily.piBd, index, word, piControlTable()); }
    bool Engine::wordTrxCh(TrackParameters& p, const size_t index, const uint32_t word) { return TrxHatCandidate::setWord(p.mdGndFamily.trxCh, index, word, TrxHatCandidate::Variant::Closed); }
    bool Engine::wordTrxOh(TrackParameters& p, const size_t index, const uint32_t word) { return TrxHatCandidate::setWord(p.mdGndFamily.trxOh, index, word, TrxHatCandidate::Variant::Open); }
    bool Engine::wordTrxCp(TrackParameters& p, const size_t index, const uint32_t word) { return TrxCpCandidate::setWord(p.mdGndFamily.trxCp, index, word); }
    bool Engine::wordTrxCb(TrackParameters& p, const size_t index, const uint32_t word) { return TrxCbCandidate::setWord(p.mdGndFamily.trxCb, index, word, m_trxCbFna.view(m_tableSource).decay); }
    bool Engine::wordTrxCy(TrackParameters& p, const size_t index, const uint32_t word) { return TrxCyCandidate::setWord(p.mdGndFamily.trxCy, index, word); }
    bool Engine::wordTrxMa(TrackParameters& p, const size_t index, const uint32_t word) { return TrxMaCandidate::setWord(p.mdGndFamily.trxMa, index, word); }
    bool Engine::wordTrxCl(TrackParameters& p, const size_t index, const uint32_t word) { return TrxClCandidate::setWord(p.mdGndFamily.trxCl, index, word); }
    bool Engine::wordPiLater(TrackParameters& p, const size_t index, const uint32_t word)
    {
        return withPiRaw(p.machine, p, [&](auto tag, auto& raw) {
            using M = typename decltype(tag)::type;
            return M::setWord(raw, index, word, piTablesFor<M>());
        });
    }
    bool Engine::wordInp(TrackParameters& p, const size_t index, const uint32_t word)
    { const auto kind = inpKindOf(p.machine); return InpCandidate::setWord(kind, p.mdGndFamily.inp[size_t(kind)], index, word, inpTables()); }
    bool Engine::wordTrxS2(TrackParameters& p, const size_t index, const uint32_t word) { return TrxS2Candidate::setWord(p.mdGndFamily.trxS2, index, word); }
    bool Engine::wordE12Bd(TrackParameters& p, const size_t index, const uint32_t word) { return E12BdCandidate::setWord(p.mdGndFamily.e12Bd, index, word); }
    bool Engine::wordE12Single(TrackParameters& p, const size_t index, const uint32_t word)
    { const auto kind = e12KindOf(p.machine); return E12SingleCandidate::setWord(kind, p.mdGndFamily.e12Single[e12SingleSlot(kind)], index, word); }
    bool Engine::wordE12Pair(TrackParameters& p, const size_t index, const uint32_t word)
    { const auto kind = e12KindOf(p.machine); return E12PairCandidate::setWord(kind, e12Tables(), p.mdGndFamily.e12Pair[e12PairSlot(kind)], index, word); }
    bool Engine::wordMm(TrackParameters& p, const size_t index, const uint32_t word) { return MmMachineCandidate::setWord(p.mdGndFamily.mm, index, word); }
    bool Engine::wordMiVa(TrackParameters& p, const size_t index, const uint32_t word) { return MiVaCandidate::setWord(p.mdGndFamily.miVa, index, word); }
    bool Engine::wordMiSynth(TrackParameters& p, const size_t index, const uint32_t word) { return MiVcfCandidate::setWord(p.mdGndFamily.miSynth[miSynthSlot(p.machine)], index, word); }
    bool Engine::wordMiPerc(TrackParameters& p, const size_t index, const uint32_t word) { return MiNoisCandidate::setWord(p.mdGndFamily.miPerc[miPercKindOf(p.machine)], index, word); }
    bool Engine::wordPhys(TrackParameters& p, const size_t index, const uint32_t word) { return miphys::PhysSource::setWord(p.mdGndFamily.phys, index, word); }
    bool Engine::wordFaust(TrackParameters& p, const size_t index, const uint32_t word) { return faustlaw::setWord(faustSlotOf(p.machine), p.mdGndFamily.faust[std::min(faustSlotOf(p.machine), fausttable::slotCount - 1)], index, word); }
    bool Engine::wordCircuit(TrackParameters& p, const size_t index, const uint32_t word) { return CircuitCandidate::setWord(p.mdGndFamily.circuit, index, word); }
    bool Engine::wordVa2(TrackParameters& p, const size_t index, const uint32_t word) { return Va2Candidate::setWord(p.mdGndFamily.va2, index, word); }
    bool Engine::wordPartials(TrackParameters& p, const size_t index, const uint32_t word) { return PartialsCandidate::setWord(p.mdGndFamily.partials, index, word); }
    bool Engine::wordChaos(TrackParameters& p, const size_t index, const uint32_t word) { return ChaosCandidate::setWord(p.mdGndFamily.chaos, index, word); }
    bool Engine::wordMulti(TrackParameters& p, const size_t index, const uint32_t word) { return MultiCandidate::setWord(p.mdGndFamily.multi, index, word); }
    bool Engine::wordWave(TrackParameters& p, const size_t index, const uint32_t word) { return WaveCandidate::setWord(p.mdGndFamily.wave, index, word); }
    bool Engine::wordGranular(TrackParameters& p, const size_t index, const uint32_t word) { return GranularCandidate::setWord(p.mdGndFamily.granular, index, word); }

    namespace
    {
        using Raw = GndControlCandidate::Raw;
        // ---- the voice log writers: the machine's raw controls into the log entry's 24 words (the former Engine::logVoice switch; a machine without one logs no words) ----
        template<size_t N> void put(int32_t* words, const int32_t (&w)[N]) { for(size_t i = 0; i < N; ++i) words[i] = w[i]; }
        void logGndSin(const TrackParameters& p, const Raw* rawOverride, int32_t* e)
        { const auto& c = rawOverride ? *rawOverride : p.mdGndSinCandidate.rawControls; e[0] = int32_t(c.pitch); e[1] = int32_t(c.decay); e[2] = int32_t(c.ramp); e[3] = int32_t(c.rampDecay); }
        void logGndNs(const TrackParameters& p, const Raw*, int32_t* e) { e[0] = int32_t(p.mdGndFamily.ns.decay); }
        void logGndIm(const TrackParameters& p, const Raw*, int32_t* e) { const auto& f = p.mdGndFamily; e[0] = f.im.up; e[1] = f.im.upValue; e[2] = f.im.down; e[3] = f.im.downValue; }
        void logTrxBd(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxBd; put(e, {r.dec, r.strt, r.pitch, r.rampK, r.rampD, r.thrHi, r.thrLo, r.kneeHi, r.kneeLo, r.kneeGain, r.nzLevel, r.nzDecay, r.harm}); }
        void logE12Bd(const TrackParameters& p, const Raw*, int32_t* e) { for(size_t i = 0; i < 10; ++i) e[i] = p.mdGndFamily.e12Bd.raw.y[i + 1]; }
        void logPiBd(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piBd; put(e, {r.ptch, r.dec, r.hard, r.hamr, r.tens, r.damp}); }
        void logTrxSd(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxSd; put(e, {r.dec, r.noiseDecay, r.ampA, r.ampB, r.snap, r.noiseLevel, r.pitchA, r.pitchB, r.clipDecay, r.bump, r.pidx, r.bumpDecay}); }
        template<class R> void logTrxXtLike(const R& r, int32_t* e) { put(e, {r.dec, r.pitch, r.rampK, r.thrHi, r.thrLo, r.step, r.rampD, r.envStart, r.windowGain}); }
        void logTrxXt(const TrackParameters& p, const Raw*, int32_t* e) { logTrxXtLike(p.mdGndFamily.trxXt, e); }
        void logTrxXc(const TrackParameters& p, const Raw*, int32_t* e) { logTrxXtLike(p.mdGndFamily.trxXc, e); }
        void logTrxRs(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.trxRs; put(e, {r.dec, r.pitch, r.thr, r.step}); }
        void logTrxB2(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxB2; put(e, {r.inc, r.sweep0, r.decay2, r.hold, r.g5, r.g6, r.g7, r.g8, r.shift, r.rounding, r.tick0, r.click0}); }
        template<class R> void logTrxHat(const R& r, int32_t* e) { put(e, {r.step, r.decay, r.pidx1, r.row1, r.noise, r.pidx2, r.row2, r.gain, r.hold, r.gap}); }
        void logTrxCh(const TrackParameters& p, const Raw*, int32_t* e) { logTrxHat(p.mdGndFamily.trxCh, e); }
        void logTrxOh(const TrackParameters& p, const Raw*, int32_t* e) { logTrxHat(p.mdGndFamily.trxOh, e); }
        void logTrxCp(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxCp; put(e, {r.burst1, r.burst2, r.decay1, r.roomDecay, r.pidxB, r.rowB, r.pidxC, r.rowC, r.pidxA, r.rowA, r.room, r.count1, r.count2, r.count3}); }
        void logTrxCb(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxCb; put(e, {r.decay, r.bumpDecay, r.step1, r.step2, r.gain1, r.gain2, r.clip1, r.clip2, r.pidx1, r.pidx2, r.bump}); }
        void logTrxCy(const TrackParameters& p, const Raw*, int32_t* e)
        {
            const auto& r = p.mdGndFamily.trxCy;
            e[0] = r.decayB; for(size_t i = 0; i < 6; ++i) e[1 + i] = r.gains[i]; e[7] = r.pidxA2; e[8] = r.pidxB1; e[9] = r.pidxB2; e[10] = r.gainA; e[11] = r.row; e[12] = r.decayA;
        }
        void logTrxMa(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& r = p.mdGndFamily.trxMa; put(e, {r.attackBlocks, r.attackStep, r.sustainBlocks, r.releaseBlocks, r.releaseStep, r.threshold, r.pidxB, r.rowB, r.pidxC, r.pidxA, r.gainRate}); }
        void logTrxCl(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.trxCl; put(e, {r.decay, r.plateau, r.step1, r.step2, r.pidx, r.row, r.gain2, r.click}); }
        void logTrxS2(const TrackParameters& p, const Raw*, int32_t* e)
        {
            const auto& r = p.mdGndFamily.trxS2;
            put(e, {r.pidx, r.bodyDecay, r.ampA, r.ampB, r.decaySwitch, r.charge, r.step1, r.step2, r.whiteLevel, r.ramp1, r.ramp2, r.noiseRise, r.noiseFall, r.sweepDecay1, r.sweepDecay2, r.rowA, r.pidxB, r.dustThreshold, r.rowB, r.noiseSwitch});
        }
        void logPiMt(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piMt; put(e, {r.ptch, r.dec, r.hard, r.hamr, r.tune, r.pos, r.size, r.loss}); }
        void logPiMl(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piMl; put(e, {r.ptch, r.dec, r.hard, r.radius, r.tens, r.tensDecay, r.gain}); }
        void logPiSd(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piSd; put(e, {r.ptch, r.dec, r.hard, r.hamr, r.tens, r.rvol, r.rdec, r.ring}); }
        void logPiRs(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piRs; put(e, {r.ptch, r.dec, r.hard, r.y4, r.y5, r.rvol, r.rdec, r.ring}); }
        void logPiRc(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piRc; put(e, {r.ptch, r.dec, r.hard, r.ring, r.step, r.ag, r.au, r.br, r.grab}); }
        void logPiCc(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piCc; put(e, {r.ptch, r.dec, r.hard, r.ring, r.step, r.ag, r.au, r.br, r.grab}); }
        void logPiHh(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piHh; put(e, {r.ptch, r.dec, r.clsn, r.ring, r.step, r.ag, r.au, r.br, r.clos}); }
        void logPiMa(const TrackParameters& p, const Raw*, int32_t* e) { const auto& r = p.mdGndFamily.piMa.raw; put(e, {r.threshold, r.gain, r.pulseDecay, r.leak, r.c1, r.c2}); }
        void logEfm(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& y = p.mdGndFamily.efm[size_t(efmKindOf(p.machine))].y; for(size_t i = 0; i < 14; ++i) e[i] = y[i + 1]; }   // y1..y14 (a machine's own control count is the reader's business)
        void logE12(const TrackParameters& p, const Raw*, int32_t* e)
        {
            const auto& f = p.mdGndFamily;
            const auto& raw = isE12SingleMachine(p.machine) ? f.e12Single[e12SingleSlot(e12KindOf(p.machine))].raw : f.e12Pair[e12PairSlot(e12KindOf(p.machine))].raw;
            for(size_t i = 0; i < 11; ++i) e[i] = raw.y[i + 1];   // y1..y11
            e[11] = raw.hasY11 ? 1 : 0;
        }
        void logInp(const TrackParameters& p, const Raw*, int32_t* e)
        { const auto& raw = p.mdGndFamily.inp[size_t(inpKindOf(p.machine))].raw; for(size_t i = 0; i < 8; ++i) e[i] = raw[i]; }

        // ---- the knob hooks: the eight positional knobs through the Session's typed setter (the former Session::setMachineKnobs switch) ----
        using Knobs = std::array<double, 8>;
        template<size_t N> std::array<double, N> first(const Knobs& k) { std::array<double, N> out{}; for(size_t i = 0; i < N; ++i) out[i] = k[i]; return out; }
        template<bool (Session::*F)(size_t, const Knobs&)> bool knobs8(Session& s, const size_t t, const Knobs& k) { return (s.*F)(t, k); }
        template<size_t N, bool (Session::*F)(size_t, const std::array<double, N>&)> bool knobsN(Session& s, const size_t t, const Knobs& k) { return (s.*F)(t, first<N>(k)); }
        bool knobsTrxBd(Session& s, const size_t t, const Knobs& k)
        {   // TRX-BD has no Session forwarder: the C ABI wrote the parameters itself (fna_set_trx_bd_knobs)
            auto p = s.trackParameters(t);
            if(!TrxBdCandidate::fromKnobs(recordMachineKnobs(p, k), p.mdGndFamily.trxBd)) return false;
            return s.setTrackParameters(t, p);
        }
        bool knobsE12Single(Session& s, const size_t t, const Knobs& k) { return s.setE12SingleKnobs(t, e12KindOf(s.trackParameters(t).machine), k); }
        bool knobsE12Pair(Session& s, const size_t t, const Knobs& k) { return s.setE12PairKnobs(t, e12KindOf(s.trackParameters(t).machine), k); }
    }

    // ---- the table: one row per machine enumerator, built at compile time ------------------------------------------------------------------------
    namespace
    {
        using Hooks = Engine::MachineHooks;
        using Voice = Engine::SourceVoice;
        // The cell operations of a machine whose state is a plain object of type T (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) 1.5).
        template<class T> struct Cell
        {
            static void construct(Voice& v) { new(static_cast<void*>(v.machineState)) T(); }
            static void destroy(Voice& v) { v.state<T>().~T(); }
        };
        template<class T> struct OwnChain { static constexpr MmMachineCandidate* (*hook)(Voice&, double, const MmSharedTables&) = nullptr; };
        template<class S> struct OwnChain<MiMmVoice<S>>
        {
            // The cell's Monomachine chain, prepared (the pool's track chain in Para / Poly; the mono render prepares the same object in its init hook).
            static MmMachineCandidate* chain(Voice& v, const double sampleRate, const MmSharedTables& tables)
            {
                auto& cell = v.state<MiMmVoice<S>>();
                if(!cell.prepared() && !cell.prepare(sampleRate, tables)) return nullptr;
                return &cell.chainState();
            }
            static constexpr MmMachineCandidate* (*hook)(Voice&, double, const MmSharedTables&) = &chain;
        };
        template<class T> constexpr Hooks withCell(Hooks h) { h.construct = &Cell<T>::construct; h.destroy = &Cell<T>::destroy; h.ownChain = OwnChain<T>::hook; return h; }
        // Calls f(std::integral_constant<size_t, S>) for every slot S of the list (the Faust rows of the table below).
        template<class F, size_t... S> constexpr void forEachSlot(const F& f, std::index_sequence<S...>) { (f(std::integral_constant<size_t, S>{}), ...); }
        constexpr bool rowsCovered(const std::array<Hooks, 256>& t)
        {
            // every machine of the registry has a render hook, except the two the dispatchers handle themselves
            for(const auto& r : machineTable::table)
            {
                const bool self = r.type == MachineType::MdGndSinCandidate || r.type == MachineType::MdGndEmptyCandidate;
                if((t[size_t(r.type)].render == nullptr) != self) return false;
                if(t[size_t(r.type)].idleRenders && t[size_t(r.type)].prepared == nullptr) return false;
                if((t[size_t(r.type)].construct == nullptr) != (t[size_t(r.type)].destroy == nullptr)) return false;
                // every machine takes a lock word except GND-SIN (its raw controls are the GND knobs) and GND-EMPTY; every machine has a knob page except
                // GND-NS, GND-IM (raw controls set elsewhere) and GND-EMPTY; the inputs take no note pitch and hold no pool voice
                if((t[size_t(r.type)].setWord == nullptr) != self) return false;
                const bool noKnobs = r.type == MachineType::MdGndNsCandidate || r.type == MachineType::MdGndImCandidate || r.type == MachineType::MdGndEmptyCandidate;
                if((t[size_t(r.type)].setKnobs == nullptr) != noKnobs) return false;
                if(isInpMachine(r.type) && (t[size_t(r.type)].notePitches || t[size_t(r.type)].poolSustains)) return false;
            }
            return true;
        }
    }

    const Engine::MachineHooks& Engine::machineHooks(const MachineType _machine)
    {
        static constexpr std::array<Hooks, 256> table = []() constexpr {
            std::array<Hooks, 256> t{};
            const auto set = [&t](const MachineType m, const Hooks h) { t[size_t(m)] = h; };
            // One row per machine: {init, render, prepared (the idle gate), idleRenders (the cached machine renders on while silent), setWord, logWords,
            // setKnobs, notePitches, poolSustains}; withCell<T> adds the cell constructor and destructor of a machine whose voice state is a T.
            set(MachineType::MdGndSinCandidate, {nullptr, nullptr, nullptr, false, nullptr, &logGndSin, &knobsN<4, &Session::setGndRawKnobs>, true, false});
            set(MachineType::MdGndNsCandidate, {&Engine::initGndNs, &Engine::renderGndNs, &Engine::preparedGndNs, true, &Engine::wordGndNs, &logGndNs, nullptr, false, false});
            set(MachineType::MdGndImCandidate, withCell<GndImRawSourceCandidate>({&Engine::initGndIm, &Engine::renderGndIm, &Engine::preparedGndIm, false, &Engine::wordGndIm, &logGndIm, nullptr, false, false}));
            set(MachineType::MdGndEmptyCandidate, {});
            set(MachineType::MdTrxBdCandidate, withCell<TrxBdCandidate>({&Engine::initTrxBd, &Engine::renderTrxBd, &Engine::preparedTrxBd, true, &Engine::wordTrxBd, &logTrxBd, &knobsTrxBd, true, false}));
            set(MachineType::MdTrxSdCandidate, withCell<TrxSdCandidate>({&Engine::initTrxSd, &Engine::renderTrxSd, &Engine::preparedTrxSd, true, &Engine::wordTrxSd, &logTrxSd, &knobs8<&Session::setTrxSdKnobs>, true, false}));
            set(MachineType::MdTrxXtCandidate, withCell<TrxXtCandidate>({&Engine::initTrxXt, &Engine::renderTrxXt, &Engine::preparedTrxXt, true, &Engine::wordTrxXt, &logTrxXt, &knobsN<7, &Session::setTrxXtKnobs>, true, false}));
            set(MachineType::MdTrxXcCandidate, withCell<TrxXtCandidate>({&Engine::initTrxXc, &Engine::renderTrxXc, &Engine::preparedTrxXc, true, &Engine::wordTrxXc, &logTrxXc, &knobsN<7, &Session::setTrxXcKnobs>, true, false}));
            set(MachineType::MdTrxRsCandidate, withCell<TrxRsCandidate>({&Engine::initTrxRs, &Engine::renderTrxRs, &Engine::preparedTrxRs, true, &Engine::wordTrxRs, &logTrxRs, &knobsN<3, &Session::setTrxRsKnobs>, true, false}));
            set(MachineType::MdTrxB2Candidate, withCell<TrxB2Candidate>({&Engine::initTrxB2, &Engine::renderTrxB2, &Engine::preparedTrxB2, true, &Engine::wordTrxB2, &logTrxB2, &knobs8<&Session::setTrxB2Knobs>, true, false}));
            for(size_t k = 0; k < efmKindCount; ++k)
                set(MachineType(size_t(MachineType::MdEfmBdCandidate) + k), withCell<EfmVoice>({&Engine::initEfm, &Engine::renderEfm, &Engine::preparedEfm, true, &Engine::wordEfm, &logEfm, &knobs8<&Session::setEfmKnobs>, true, false}));
            set(MachineType::MdPiMaCandidate, withCell<PiMaCandidate>({&Engine::initPiMa, &Engine::renderPiMa, &Engine::preparedPiMa, true, &Engine::wordPiMa, &logPiMa, &knobsN<5, &Session::setPiMaKnobs>, false, false}));
            set(MachineType::MdPiBdCandidate, withCell<PiBdCandidate>({&Engine::initPiBd, &Engine::renderPiBd, &Engine::preparedPiBd, true, &Engine::wordPiBd, &logPiBd, &knobsN<6, &Session::setPiBdKnobs>, true, false}));
            set(MachineType::MdTrxChCandidate, withCell<TrxHatCandidate>({&Engine::initTrxCh, &Engine::renderTrxCh, &Engine::preparedTrxCh, true, &Engine::wordTrxCh, &logTrxCh, &knobsN<5, &Session::setTrxChKnobs>, true, false}));
            set(MachineType::MdTrxOhCandidate, withCell<TrxHatCandidate>({&Engine::initTrxOh, &Engine::renderTrxOh, &Engine::preparedTrxOh, true, &Engine::wordTrxOh, &logTrxOh, &knobsN<5, &Session::setTrxOhKnobs>, true, false}));
            set(MachineType::MdTrxCpCandidate, withCell<TrxCpCandidate>({&Engine::initTrxCp, &Engine::renderTrxCp, &Engine::preparedTrxCp, true, &Engine::wordTrxCp, &logTrxCp, &knobs8<&Session::setTrxCpKnobs>, true, false}));
            set(MachineType::MdTrxCbCandidate, withCell<TrxCbCandidate>({&Engine::initTrxCb, &Engine::renderTrxCb, &Engine::preparedTrxCb, true, &Engine::wordTrxCb, &logTrxCb, &knobsN<6, &Session::setTrxCbKnobs>, true, false}));
            set(MachineType::MdTrxCyCandidate, withCell<TrxCyCandidate>({&Engine::initTrxCy, &Engine::renderTrxCy, &Engine::preparedTrxCy, true, &Engine::wordTrxCy, &logTrxCy, &knobsN<6, &Session::setTrxCyKnobs>, true, false}));
            set(MachineType::MdTrxMaCandidate, withCell<TrxMaCandidate>({&Engine::initTrxMa, &Engine::renderTrxMa, &Engine::preparedTrxMa, true, &Engine::wordTrxMa, &logTrxMa, &knobs8<&Session::setTrxMaKnobs>, true, false}));
            set(MachineType::MdTrxClCandidate, withCell<TrxClCandidate>({&Engine::initTrxCl, &Engine::renderTrxCl, &Engine::preparedTrxCl, true, &Engine::wordTrxCl, &logTrxCl, &knobsN<6, &Session::setTrxClKnobs>, true, false}));
            {
                const auto pi = [](void (*log)(const TrackParameters&, const GndControlCandidate::Raw*, int32_t*)) constexpr
                { return Hooks{&Engine::initPiLater, &Engine::renderPiLater, &Engine::preparedPiLater, true, &Engine::wordPiLater, log, &knobs8<&Session::setPiKnobs>, true, false}; };
                set(MachineType::MdPiMtCandidate, withCell<PiMtCandidate>(pi(&logPiMt))); set(MachineType::MdPiMlCandidate, withCell<PiMlCandidate>(pi(&logPiMl)));
                set(MachineType::MdPiSdCandidate, withCell<PiSdCandidate>(pi(&logPiSd))); set(MachineType::MdPiRcCandidate, withCell<PiRcCandidate>(pi(&logPiRc)));
                set(MachineType::MdPiCcCandidate, withCell<PiCcCandidate>(pi(&logPiCc))); set(MachineType::MdPiHhCandidate, withCell<PiHhCandidate>(pi(&logPiHh)));
                set(MachineType::MdPiRsCandidate, withCell<PiRsCandidate>(pi(&logPiRs)));
            }
            for(size_t m = size_t(MachineType::MdInpGaCandidate); m <= size_t(MachineType::MdInpEbCandidate); ++m)
                set(MachineType(m), {nullptr, &Engine::renderInp, nullptr, false, &Engine::wordInp, &logInp, &knobs8<&Session::setInpKnobs>, false, false});
            set(MachineType::MdTrxS2Candidate, withCell<TrxS2Candidate>({&Engine::initTrxS2, &Engine::renderTrxS2, &Engine::preparedTrxS2, true, &Engine::wordTrxS2, &logTrxS2, &knobs8<&Session::setTrxS2Knobs>, true, false}));
            set(MachineType::MdE12BdCandidate, withCell<E12BdCandidate>({&Engine::initE12Bd, &Engine::renderE12Bd, &Engine::preparedE12Bd, true, &Engine::wordE12Bd, &logE12Bd, &knobs8<&Session::setE12BdKnobs>, true, false}));
            for(size_t m = size_t(MachineType::MdE12BdCandidate) + 1; m <= size_t(e12LastMachine); ++m)
            {
                if(isE12SingleMachine(MachineType(m))) set(MachineType(m), withCell<E12SingleCandidate>({&Engine::initE12Single, &Engine::renderE12Single, &Engine::preparedE12Single, true, &Engine::wordE12Single, &logE12, &knobsE12Single, true, false}));
                else if(isE12PairMachine(MachineType(m))) set(MachineType(m), withCell<E12PairCandidate>({&Engine::initE12Pair, &Engine::renderE12Pair, &Engine::preparedE12Pair, true, &Engine::wordE12Pair, &logE12, &knobsE12Pair, true, false}));
            }
            set(MachineType::MdSamplePlayerCandidate, withCell<MdSamplePlayer>({&Engine::initSample, &Engine::renderSample, &Engine::preparedSample, true, &Engine::wordSample, nullptr, &knobs8<&Session::setMdSampleKnobs>, false, false}));
            set(MachineType::MdRamRecorderCandidate, {&Engine::initRecorder, &Engine::renderRecorder, &Engine::preparedRecorder, true, &Engine::wordRecorder, nullptr, &knobs8<&Session::setMdRecorderKnobs>, false, false});
            for(size_t k = 0; k < MmMachineCandidate::kindCount; ++k)
                set(mmMachineOf(MmMachineCandidate::Kind(k)), withCell<MmMachineCandidate>({&Engine::initMm, &Engine::renderMm, &Engine::preparedMm, false, &Engine::wordMm, nullptr, &knobs8<&Session::setMmKnobs>, true, false}));
            set(MachineType::MdMiVaCandidate, withCell<MiMmVoice<MiVaCandidate>>({&Engine::initMiVa, &Engine::renderMiVa, &Engine::preparedMiVa, false, &Engine::wordMiVa, nullptr, &knobs8<&Session::setMiVaKnobs>, true, true}));
            {
                // the Plaits synth machines (ids 129..139): one object type each, one word law, one knob setter, a held pool voice
                const auto synth = [](auto init, auto render, auto prepared) constexpr { return Hooks{init, render, prepared, false, &Engine::wordMiSynth, nullptr, &knobs8<&Session::setMiSynthKnobs>, true, true}; };
                set(MachineType::MdMiVcfCandidate, withCell<MiMmVoice<MiVcfCandidate>>(synth(&Engine::initMiSynth<MiVcfCandidate>, &Engine::renderMiSynth<MiVcfCandidate>, &Engine::preparedMiSynth<MiVcfCandidate>)));
                set(MachineType::MdMiPdCandidate, withCell<MiMmVoice<MiPdCandidate>>(synth(&Engine::initMiSynth<MiPdCandidate>, &Engine::renderMiSynth<MiPdCandidate>, &Engine::preparedMiSynth<MiPdCandidate>)));
                set(MachineType::MdMiTerrCandidate, withCell<MiMmVoice<MiTerrCandidate>>(synth(&Engine::initMiSynth<MiTerrCandidate>, &Engine::renderMiSynth<MiTerrCandidate>, &Engine::preparedMiSynth<MiTerrCandidate>)));
                set(MachineType::MdMiStrmCandidate, withCell<MiMmVoice<MiStrmCandidate>>(synth(&Engine::initMiSynth<MiStrmCandidate>, &Engine::renderMiSynth<MiStrmCandidate>, &Engine::preparedMiSynth<MiStrmCandidate>)));
                set(MachineType::MdMiChipCandidate, withCell<MiMmVoice<MiChipCandidate>>(synth(&Engine::initMiSynth<MiChipCandidate>, &Engine::renderMiSynth<MiChipCandidate>, &Engine::preparedMiSynth<MiChipCandidate>)));
                set(MachineType::MdMiShapCandidate, withCell<MiMmVoice<MiShapCandidate>>(synth(&Engine::initMiSynth<MiShapCandidate>, &Engine::renderMiSynth<MiShapCandidate>, &Engine::preparedMiSynth<MiShapCandidate>)));
                set(MachineType::MdMiFmCandidate, withCell<MiMmVoice<MiFmCandidate>>(synth(&Engine::initMiSynth<MiFmCandidate>, &Engine::renderMiSynth<MiFmCandidate>, &Engine::preparedMiSynth<MiFmCandidate>)));
                set(MachineType::MdMiFofCandidate, withCell<MiMmVoice<MiFofCandidate>>(synth(&Engine::initMiSynth<MiFofCandidate>, &Engine::renderMiSynth<MiFofCandidate>, &Engine::preparedMiSynth<MiFofCandidate>)));
                set(MachineType::MdMiAddCandidate, withCell<MiMmVoice<MiAddCandidate>>(synth(&Engine::initMiSynth<MiAddCandidate>, &Engine::renderMiSynth<MiAddCandidate>, &Engine::preparedMiSynth<MiAddCandidate>)));
                set(MachineType::MdMiChrdCandidate, withCell<MiMmVoice<MiChrdCandidate>>(synth(&Engine::initMiSynth<MiChrdCandidate>, &Engine::renderMiSynth<MiChrdCandidate>, &Engine::preparedMiSynth<MiChrdCandidate>)));
                set(MachineType::MdMiSwrmCandidate, withCell<MiMmVoice<MiSwrmCandidate>>(synth(&Engine::initMiSynth<MiSwrmCandidate>, &Engine::renderMiSynth<MiSwrmCandidate>, &Engine::preparedMiSynth<MiSwrmCandidate>)));
            }
            {
                // the Plaits noise, physical-modelling and drum machines (ids 141..147): the sustained models hold their pool voice, the drums run out
                const auto perc = [](auto init, auto render, auto prepared, const bool sustains) constexpr { return Hooks{init, render, prepared, false, &Engine::wordMiPerc, nullptr, &knobs8<&Session::setMiPercKnobs>, true, sustains}; };
                set(MachineType::MdMiNoisCandidate, withCell<MiMmVoice<MiNoisCandidate>>(perc(&Engine::initMiPlaits<MiNoisCandidate>, &Engine::renderMiPlaits<MiNoisCandidate>, &Engine::preparedMiPlaits<MiNoisCandidate>, true)));
                set(MachineType::MdMiPartCandidate, withCell<MiMmVoice<MiPartCandidate>>(perc(&Engine::initMiPlaits<MiPartCandidate>, &Engine::renderMiPlaits<MiPartCandidate>, &Engine::preparedMiPlaits<MiPartCandidate>, true)));
                set(MachineType::MdMiStrCandidate, withCell<MiMmVoice<MiStrCandidate>>(perc(&Engine::initMiPlaits<MiStrCandidate>, &Engine::renderMiPlaits<MiStrCandidate>, &Engine::preparedMiPlaits<MiStrCandidate>, true)));
                set(MachineType::MdMiModlCandidate, withCell<MiMmVoice<MiModlCandidate>>(perc(&Engine::initMiPlaits<MiModlCandidate>, &Engine::renderMiPlaits<MiModlCandidate>, &Engine::preparedMiPlaits<MiModlCandidate>, true)));
                set(MachineType::MdMiBdCandidate, withCell<MiMmVoice<MiBdCandidate>>(perc(&Engine::initMiPlaits<MiBdCandidate>, &Engine::renderMiPlaits<MiBdCandidate>, &Engine::preparedMiPlaits<MiBdCandidate>, false)));
                set(MachineType::MdMiSdCandidate, withCell<MiMmVoice<MiSdCandidate>>(perc(&Engine::initMiPlaits<MiSdCandidate>, &Engine::renderMiPlaits<MiSdCandidate>, &Engine::preparedMiPlaits<MiSdCandidate>, false)));
                set(MachineType::MdMiHhCandidate, withCell<MiMmVoice<MiHhCandidate>>(perc(&Engine::initMiPlaits<MiHhCandidate>, &Engine::renderMiPlaits<MiHhCandidate>, &Engine::preparedMiPlaits<MiHhCandidate>, false)));
            }
            {
                using miphys::Kind;
                const auto phys = [&set](const MachineType m, auto init, auto render, auto prepared)
                { set(m, withCell<MiMmVoice<miphys::PhysSource>>({init, render, prepared, false, &Engine::wordPhys, nullptr, &knobs8<&Session::setPhysKnobs>, true, true})); };
                phys(MachineType::MdRgModalCandidate, &Engine::initPhys<Kind::RgModal>, &Engine::renderPhys<Kind::RgModal>, &Engine::preparedPhys<Kind::RgModal>);
                phys(MachineType::MdRgStringCandidate, &Engine::initPhys<Kind::RgString>, &Engine::renderPhys<Kind::RgString>, &Engine::preparedPhys<Kind::RgString>);
                phys(MachineType::MdRgSympCandidate, &Engine::initPhys<Kind::RgSymp>, &Engine::renderPhys<Kind::RgSymp>, &Engine::preparedPhys<Kind::RgSymp>);
                phys(MachineType::MdRgFmvCandidate, &Engine::initPhys<Kind::RgFmv>, &Engine::renderPhys<Kind::RgFmv>, &Engine::preparedPhys<Kind::RgFmv>);
                phys(MachineType::MdElModalCandidate, &Engine::initPhys<Kind::ElModal>, &Engine::renderPhys<Kind::ElModal>, &Engine::preparedPhys<Kind::ElModal>);
                phys(MachineType::MdElBowedCandidate, &Engine::initPhys<Kind::ElBowed>, &Engine::renderPhys<Kind::ElBowed>, &Engine::preparedPhys<Kind::ElBowed>);
            }
            // Every built Faust slot (fnaFaustTable.h): its enumerator (id - 2), its state type, the shared word law and knob setter; the note pitches the first
            // knob; the slot's .dsp says whether a NoteOff fades its pool voice (fna_pool_sustains).
            forEachSlot([&set](const auto slot) constexpr {
                constexpr size_t S = decltype(slot)::value;
                set(MachineType(fausttable::slots[S].id - 2), withCell<FaustMachine<S>>({&Engine::initFaust<S>, &Engine::renderFaust<S>, &Engine::preparedFaust<S>, false, &Engine::wordFaust, nullptr,
                    &knobs8<&Session::setFaustKnobs>, true, fausttable::slots[S].poolSustains}));
            }, fausttable::BuiltSlots{});
            {   // P12b: CIRCUIT holds a played note's gate on its held rows and releases them by itself
                auto circuit = withCell<CircuitCandidate>({&Engine::initCircuit, &Engine::renderCircuit, &Engine::preparedCircuit, false, &Engine::wordCircuit, nullptr, &knobs8<&Session::setCircuitKnobs>, true, true});
                circuit.hold = &Engine::holdCircuit; circuit.noteOff = &Engine::noteOffCircuit;
                set(MachineType::MdCircuitCandidate, circuit);
            }
            set(MachineType::MdVa2Candidate, withCell<MiMmVoice<Va2Candidate>>({&Engine::initVa2, &Engine::renderVa2, &Engine::preparedVa2, false, &Engine::wordVa2, nullptr, &knobs8<&Session::setVa2Knobs>, true, true}));
            set(MachineType::MdPartialsCandidate, withCell<MiMmVoice<PartialsCandidate>>({&Engine::initPartials, &Engine::renderPartials, &Engine::preparedPartials, false, &Engine::wordPartials, nullptr, &knobs8<&Session::setPartialsKnobs>, true, true}));
            set(MachineType::MdChaosCandidate, withCell<MiMmVoice<ChaosCandidate>>({&Engine::initChaos, &Engine::renderChaos, &Engine::preparedChaos, false, &Engine::wordChaos, nullptr, &knobs8<&Session::setChaosKnobs>, true, true}));
            set(MachineType::MdMultiCandidate, withCell<MultiCandidate>({&Engine::initMulti, &Engine::renderMulti, &Engine::preparedMulti, false, &Engine::wordMulti, nullptr, &knobs8<&Session::setMultiKnobs>, true, true}));
            set(MachineType::MdWaveCandidate, withCell<WaveCandidate>({&Engine::initWave, &Engine::renderWave, &Engine::preparedWave, false, &Engine::wordWave, nullptr, &knobs8<&Session::setWaveKnobs>, true, true}));
            set(MachineType::MdGrSmpCandidate, withCell<MiMmVoice<GranularCandidate>>({&Engine::initGrSmp, &Engine::renderGrSmp, &Engine::preparedGrSmp, false, &Engine::wordGranular, nullptr, &knobs8<&Session::setGranularKnobs>, true, true}));
            set(MachineType::MdGrWaveCandidate, withCell<MiMmVoice<GranularCandidate>>({&Engine::initGrWave, &Engine::renderGrWave, &Engine::preparedGrWave, false, &Engine::wordGranular, nullptr, &knobs8<&Session::setGranularKnobs>, true, true}));
            return t;
        }();
#if defined(FNA_SANITIZE_BUILD)
        // Under -fsanitize=undefined GCC cannot fold the function-pointer comparisons of rowsCovered at compile time (the normal builds still
        // prove it with the static_assert); the sanitizer build checks the same rows once at run time.
        static const bool covered = rowsCovered(table);
        if(!covered) std::abort();
#else
        static_assert(rowsCovered(table), "every machine of the registry has its hooks");
#endif
        return table[uint8_t(_machine)];
    }

    void Engine::SourceVoice::resetState()
    {
        if(cellDestroy) cellDestroy(*this);
        cellType = nullptr;
        cellDestroy = nullptr;
    }

    bool Engine::SourceVoice::holds(const MachineType m) const
    {
        const auto construct = machineHooks(m).construct;
        return construct == nullptr || construct == cellType;
    }
}
