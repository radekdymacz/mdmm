// The Engine, split by concern (2026-10-28, refactor 5): this file prepare, reset, track parameters, mixer and mute entry points: the engine's shape.
// The other concerns: fnaEngineMachines.cpp, fnaEngineVoices.cpp, fnaEnginePool.cpp, fnaEngineMixer.cpp, fnaEngineLive.cpp, fnaEngineRender.cpp;
// shared helpers in fnaEngineInternal.h. Every function was moved verbatim; fnaMixGoldenTest and the fnaLiveBenchmark hashes prove the render unchanged.
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    bool Engine::prepare(const double _sampleRate, const size_t _trackCount, const size_t _busCapacity)
    {
        if(!validTrackCount(_trackCount) || _sampleRate != internalRate) return false;
        m_trackCount = _trackCount;
        // The audio-path defaults are function statics (FNA_MDCHAIN / FNA_MDVOICE getenv, a static-init guard): resolve them here on the control thread,
        // never lazily when a chain or voice is first constructed inside render (review D5, 2026-11-01).
        (void)MdTrackBlockCandidate::defaultPath(); (void)mdvoice::defaultPath(); (void)MmTrackChain::defaultPath(); (void)mm::defaultVoicePath();
        m_mixGraph.prepare(maxTrackCount, _busCapacity);
        m_mixGraph.setRate(_sampleRate);
        m_projectRate = _sampleRate;   // a Session at another project rate raises it after prepare (setProjectRate, R2)
        for(auto& strip : m_strips) { strip.prepare(_sampleRate); strip.setCompAligned(true); }   // the track strip's comp at the voiced level (gain fix 4, fnaInternalLevel.h)
        for(auto& strip : m_stripsR) { strip.prepare(_sampleRate); strip.setCompAligned(true); }
        m_stripStereo.reset();
        m_mixGraph.setActiveTracks(_trackCount);
        GeneratedMdWave generatedWave;
        m_liveMode = false;
        generatedWave.prepare();
        m_generatedWave = std::move(generatedWave);
        m_mmTables.prepare(m_tableSource);
        TrxBdFnaTransient::generate(m_trxT1, m_trxT2);
        m_trxSdFna.generate();
        m_trxXtFna.generate();
        m_trxRsFna.generate();
        m_trxB2Fna.generate();
        m_piMaFna.generate();
        m_inpFna.generate();
        EfmLaws::warm();
        m_trxHatFna.generate();
        m_trxPitchFna.generate();
        m_trxCbFna.generate();
        m_piFna.generate();
        m_e12Fna.generate();
        refreshE12PairControls();
        m_away.assign(m_trackCount, AwayMachine{});
        m_pendingNotes.assign(pendingNoteCapacity, PendingNote{});
        m_piDelay.assign(m_trackCount * pim::delayRegionWords, 0);
        m_piScratch.assign(m_trackCount, 0);
        m_poolDelay.assign(voicePoolCapacity * pim::delayRegionWords, 0);
        m_mmFxRam.assign(m_trackCount * MmMachineCandidate::fxRamWords, 0);
        m_mmDelayTracks.assign(m_trackCount * MmMachineCandidate::delayRamWords, 0);
        m_mmDelayPool.assign(voicePoolCapacity * MmMachineCandidate::delayRamWords, 0);
        m_physPool.prepare();

        m_sampleRate = _sampleRate;
        m_restHoldFrames = uint32_t(_sampleRate);   // rest below hearing: one second of a quiet output (Session sets its own)
        if(m_pool.size() != voicePoolCapacity) m_pool.assign(voicePoolCapacity, PoolVoice{});
        m_prepared = true;
        resetRuntimeState();
        m_analysisMdTrackBlockPrepared = true;
        return true;
    }

    // Everything prepare() does to runtime state except allocation. No allocation, locks or I/O.
    void Engine::resetRuntimeState(const bool keepMixGraph)
    {
        m_frame = 0;
        m_perfWriteCount = 0;
        m_perfCrossLock.fill(-1);
        m_voices.reset();
        for(auto& away : m_away) away.valid = false;
        m_pendingNoteCount = 0;
        m_inputWordsLeft.fill(0);
        m_inputWordsRight.fill(0);
        m_inputLeft = m_inputRight = nullptr;
        m_inputRemaining = 0;
        // The P-I delay memory is cleared here and nowhere else (never by a machine's init or trigger).
        std::fill(m_piDelay.begin(), m_piDelay.end(), 0);
        std::fill(m_poolDelay.begin(), m_poolDelay.end(), 0);
        std::fill(m_piScratch.begin(), m_piScratch.end(), 0);
        resetPool();
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            updatePolyphony(track, m_tracks[track].polyphony);
            resetLayerState(track);
        }
        reinit(m_analysisMdTrackBlock);
        reinit(m_srcNoise);
        m_drop.fill({}); m_trackRest.fill(0); m_restQuiet.fill(0); m_restZeroRun.fill(0); m_chainQuiet.fill(0); m_chainRest.fill(0); m_restCount = 0; m_restSkipped = 0;
        m_analysisMdTrackBlockPrepared = false;
        resetLiveState();
        reinit(m_fxLive); reinit(m_fxPost); reinit(m_fxPunch); reinit(m_fxShadow);
        m_fxEditCount = 0; reinit(m_fxTrigBits); reinit(m_fxOffBits); reinit(m_ampNoted); reinit(m_fxAuxTrack); m_fxAuxSends = false;
        reinit(m_auxIn); reinit(m_auxOut);
        m_aux.reset(); m_aux.setParams(m_auxParams);
		m_runtimeTracks = m_tracks;
        m_smoothedTracks = m_tracks;
        reinit(m_trackTransitionRemaining);
        reinit(m_mixerGates);
        reinit(m_mdAccent);
        reinit(m_mdInverted);
        reinit(m_slides);
        resetControlState();
        if(keepMixGraph) m_mixGraph.clearTails(); else m_mixGraph.reset();   // an export keeps the graph, only its tails go (RC 2026-11-02, export-graph)
        m_chainEditCount = 0; m_chainDip.fill(ChainDip{}); m_trackPlayed.reset();   // modular chain C1
        m_pendingTrack.reset();   // Roll declick: a waiting machine goes with the state it waited in
        for(size_t track = 0; track < m_trackCount; ++track) applyLayerLayouts(track);   // 11b: a layer's waiting chain layout lands (nothing plays to click)
        for(auto& strip : m_strips) { if(keepMixGraph) strip.clearTails(); else strip.clear(); }
        for(auto& strip : m_stripsR) { if(keepMixGraph) strip.clearTails(); else strip.clear(); }
        m_stripStereo.reset();
        reinit(m_mdMixerActive);
        for(size_t track = 0; track < m_trackCount; ++track) beginTrackTransition(track);
        updateMixerGates();
        reinit(m_runtimeLockMasks);
        reinit(m_mmLockedWords); reinit(m_mmRestoreWords);
        for(auto& h : m_mmHistLeft) h.fill(0);
        for(auto& h : m_mmHistRight) h.fill(0);
        std::fill(m_mmFxRam.begin(), m_mmFxRam.end(), 0);
        std::fill(m_mmDelayTracks.begin(), m_mmDelayTracks.end(), 0);
        std::fill(m_mmDelayPool.begin(), m_mmDelayPool.end(), 0);
        m_mmStereoSum = {}; m_mmBusGate.fill(1.0f); m_mmBusTarget.fill(1.0f);
        m_analysisMdTrackBlockPrepared = true;
        for(size_t track = 0; track < m_trackCount; ++track) syncInpVoice(track);   // INP machines run from the first block
    }

    // Returns the engine to the state of a freshly prepared engine: default tracks (silent until configured), no voices, no
    // samples in the bank (a host that owns the bank keeps it), the extension effects at their defaults. Buffers keep their size; nothing allocates.
    bool Engine::resetProject()
    {
        if(!m_prepared) return false;
        m_tracks.reset();
        reinit(m_trackConfigured);
        reinit(m_auxParams);
        m_mdSample.resetProject();   // empties the bank, unless the host owns it (the browser, fnaMdSampleSystem.h)
        reinit(m_runtimeLockValues);
        m_transitionTargets.reset();
        resetRuntimeState();
        return true;
    }

    void Engine::resetForExport()
    {
        if(!m_prepared) return;
        resetRuntimeState(true);
        if(m_liveMode) for(size_t track = 0; track < m_trackCount; ++track) { updateMdTrack(track, true); updateMdMixer(track, true); }   // as setLiveBlockMode: the live track blocks take the kept project again
    }

    bool Engine::validTrackParameters(const TrackParameters& _parameters)
    {
        const auto& source = _parameters.mdGndSinCandidate;
        {
            const auto& layers = _parameters.layers;   // Layers track (docs/MULTI.md)
            if(layers.count < 1 || layers.count > maxLayers || uint8_t(layers.mode) > uint8_t(LayerMode::Chaos) || layers.morph > 127) return false;
            if(layers.chaos.system >= mod::chaos::systemCount || layers.chaos.speed > 127 || layers.chaos.constant > 127 || layers.chaos.gap > 127) return false;
            for(const auto& macro : layers.macros)
            {
                if(macro.value > 127 || macro.count > maxMacroMaps) return false;
                for(const auto& map : macro.maps) if(map.layer >= maxLayers || map.word >= macroWordCount || map.depth < -127) return false;
            }
            for(const auto& f : layers.fields)
                if(f.level > 127 || f.pan > 127 || f.transpose < -48 || f.transpose > 48 || f.keyLo > 127 || f.keyHi > 127 || f.velLo > 127 || f.velHi > 127) return false;
        }
        if(isGndPlainMachine(_parameters.machine) &&
           (!GndNsRawSourceCandidate::validControls(_parameters.mdGndFamily.ns) ||
            !GndImRawSourceCandidate::validControls(_parameters.mdGndFamily.im) ||
            !TrxBdCandidate::validControls(_parameters.mdGndFamily.trxBd) ||
            !TrxSdCandidate::validControls(_parameters.mdGndFamily.trxSd) ||
            !TrxXtCandidate::validControls(_parameters.mdGndFamily.trxXt) ||
            !TrxXtCandidate::validControls(_parameters.mdGndFamily.trxXc) ||
            !TrxRsCandidate::validControls(_parameters.mdGndFamily.trxRs) ||
            !TrxB2Candidate::validControls(_parameters.mdGndFamily.trxB2) ||
            !TrxHatCandidate::validControls(_parameters.mdGndFamily.trxCh) ||
            !TrxHatCandidate::validControls(_parameters.mdGndFamily.trxOh) ||
            !TrxCpCandidate::validControls(_parameters.mdGndFamily.trxCp) ||
            !TrxCbCandidate::validControls(_parameters.mdGndFamily.trxCb) ||
            !TrxCyCandidate::validControls(_parameters.mdGndFamily.trxCy) ||
            !TrxMaCandidate::validControls(_parameters.mdGndFamily.trxMa) ||
            !TrxClCandidate::validControls(_parameters.mdGndFamily.trxCl) ||
            !MiVaCandidate::validControls(_parameters.mdGndFamily.miVa) ||
            !validMiSynthControls(_parameters.mdGndFamily.miSynth) ||
            !validMiPercControls(_parameters.mdGndFamily.miPerc) ||
            !Va2Candidate::validControls(_parameters.mdGndFamily.va2) ||
            !PartialsCandidate::validControls(_parameters.mdGndFamily.partials) ||
            !ChaosCandidate::validControls(_parameters.mdGndFamily.chaos) ||
            !miphys::PhysSource::validControls(_parameters.mdGndFamily.phys) ||
            !MultiCandidate::validControls(_parameters.mdGndFamily.multi) ||
            !WaveCandidate::validControls(_parameters.mdGndFamily.wave) ||
            !GranularCandidate::validControls(_parameters.mdGndFamily.granular) ||
            !MmMachineCandidate::validControls(_parameters.mdGndFamily.mm) ||
            !TrxS2Candidate::validControls(_parameters.mdGndFamily.trxS2) ||
            !E12BdCandidate::validControls(_parameters.mdGndFamily.e12Bd) ||
            !validE12SingleControls(_parameters.mdGndFamily.e12Single) ||
            !validE12PairControls(_parameters.mdGndFamily.e12Pair) ||
            !PiBdCandidate::validControls(_parameters.mdGndFamily.piBd) ||
            !PiMtCandidate::validControls(_parameters.mdGndFamily.piMt) || !PiMlCandidate::validControls(_parameters.mdGndFamily.piMl) ||
            !PiSdCandidate::validControls(_parameters.mdGndFamily.piSd) || !PiRcCandidate::validControls(_parameters.mdGndFamily.piRc) ||
            !PiCcCandidate::validControls(_parameters.mdGndFamily.piCc) || !PiHhCandidate::validControls(_parameters.mdGndFamily.piHh) ||
            !PiRsCandidate::validControls(_parameters.mdGndFamily.piRs) ||
            !InpCandidate::validControls(_parameters.mdGndFamily.inp[0]) || !InpCandidate::validControls(_parameters.mdGndFamily.inp[1]) ||
            !InpCandidate::validControls(_parameters.mdGndFamily.inp[2]) ||
            (isEfmMachine(_parameters.machine) &&
             !EfmLaws::validControls(efmKindOf(_parameters.machine), _parameters.mdGndFamily.efm[size_t(efmKindOf(_parameters.machine))])) ||
            !PiMaCandidate::validControls(_parameters.mdGndFamily.piMa))) return false;
        if(_parameters.machine == MachineType::MdGndSinCandidate &&
           (source.rawSource && !GndRawSourceCandidate::validControls(source.rawControls))) return false;
        return true;
    }

    // Roll declick: a new machine for a track that played in the last block waits for the bottom of the 10 ms dip (m_pendingTracks); everything else
    // lands at once, as before. The record a caller reads back (trackParameters) is the waiting one, so a push that follows builds on it.
    bool Engine::setTrackParameters(const size_t _track, const TrackParameters& _parameters)
    {
        if(_track >= m_trackCount || !validTrackParameters(_parameters)) return false;
        const bool waiting = m_pendingTrack.test(_track);
        // 11b: a new chain layout (a stage removed, swapped or moved, a node placed among the stages, a Monomachine group out) waits for the bottom of the dip too.
        const bool layout = ChainLayout::of(_parameters) != ChainLayout::of(m_tracks[_track]);
        if(m_liveMode && m_liveBlockTrack[_track] && (waiting || (m_trackPlayed.test(_track) && ((_parameters.machine != m_tracks[_track].machine && !awayHolds(_track)) || layout))))
        {
            m_pendingTracks[_track] = _parameters;
            if(!waiting)
            {
                m_pendingTrack.set(_track);
                startChainDip(_track);
            }
            return true;
        }
        return applyTrackParameters(_track, _parameters);
    }

    void Engine::startChainDip(const size_t _track)
    {
        auto& dip = m_chainDip[_track];
        if(dip.phase == 0) dip = ChainDip{0, 1};
        else if(dip.phase == 2) dip = ChainDip{chainDipFrames() - std::min(dip.position, chainDipFrames()), 1};   // on the way back up: turns round at the same gain
        else if(dip.phase == 3) dip = ChainDip{chainDipFrames(), 1};   // already at the bottom
    }

    void Engine::applyLayerLayouts(const size_t _track)
    {
        if(_track >= m_trackCount || m_layerLayoutPending[_track] == 0) return;
        for(size_t l = 1; l < maxLayers; ++l)
            if(m_layerLayoutPending[_track] & (1u << (l - 1))) m_layerLayout[_track][l - 1].to(m_layerParams[_track][l - 1]);
        m_layerLayoutPending[_track] = 0;
    }

    // A machine change that the DSP2 itself plays through: it keeps rendering the machine it last played (a word machine, GND-NS / GND-IM with a note
    // behind it) until a note names the new one (m_away, recovered behaviour, fnaMdChainSourceTest). Nothing jumps there, so it never dips.
    bool Engine::awayHolds(const size_t _track) const
    {
        if(_track >= m_away.size()) return false;
        if(m_away[_track].valid) return true;
        const auto previous = m_tracks[_track].machine;
        const bool cacheable = (isWordMachine(previous) && !isMmMachine(previous) && !isMdSampleMachine(previous) && !isInpMachine(previous)) ||
                               previous == MachineType::MdGndNsCandidate || previous == MachineType::MdGndImCandidate;
        return cacheable && m_voices[_track].gndKind == uint8_t(previous) && m_polyVoices[_track] <= 1;
    }

    // The bottom of the dip (dip phase 3, gain 0 since the end of the last block): the waiting records land before the first frame of this block.
    void Engine::applyPendingTracks()
    {
        bool layouts = false;
        for(size_t track = 0; track < m_trackCount && !layouts; ++track) layouts = m_layerLayoutPending[track] != 0;
        if(m_pendingTrack.none() && !layouts) return;
        const uint64_t editFrame = m_liveEditFrame;
        m_liveEditFrame = m_frame;   // the new machine's words start now, not at a host horizon
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(m_chainDip[track].phase == 3) applyLayerLayouts(track);   // 11b: a layer's chain layout lands with the track's
            if(!m_pendingTrack.test(track) || m_chainDip[track].phase != 3) continue;
            m_pendingTrack.reset(track);
            applyTrackParameters(track, m_pendingTracks[track]);
            if(!m_liveBlockTrack[track]) m_chainDip[track] = ChainDip{0, 2};   // the chain loop that turns phase 3 round does not see an unrouted track
        }
        m_liveEditFrame = editFrame;
    }

    bool Engine::applyTrackParameters(const size_t _track, const TrackParameters& _parameters)
    {
        const auto& source = _parameters.mdGndSinCandidate;
        const bool sourceModeChanged = m_tracks[_track].mdGndSinCandidate.referenceSource !=
            _parameters.mdGndSinCandidate.referenceSource ||
            m_tracks[_track].mdGndSinCandidate.generatedWaveSource != _parameters.mdGndSinCandidate.generatedWaveSource ||
            m_tracks[_track].mdGndSinCandidate.rawSource != source.rawSource;
        const bool rawMachineChanged = m_tracks[_track].machine != _parameters.machine &&
            ((m_tracks[_track].machine == MachineType::MdGndSinCandidate &&
              m_tracks[_track].mdGndSinCandidate.rawSource) ||
             (_parameters.machine == MachineType::MdGndSinCandidate && source.rawSource) ||
             isGndPlainMachine(m_tracks[_track].machine) || isGndPlainMachine(_parameters.machine));
        if(!isMmMachine(_parameters.machine))
        {
            for(size_t i = size_t(LockParameter::MmPageLockFirst); i <= size_t(LockParameter::MmPageLockLast); ++i) m_runtimeLockMasks[_track].reset(i);
            m_mmLockedWords[_track] = m_mmRestoreWords[_track] = 0;
        }
        if(!acceptsRawGndLocks(_parameters))
        {
            for(size_t slot = 0; slot < 4; ++slot)
            {
                m_runtimeLockMasks[_track].reset(static_cast<size_t>(LockParameter::MdGndPitch) + slot);
                m_runtimeLockMasks[_track].reset(static_cast<size_t>(LockParameter::MdMachineSlot4) + slot);
            }
        }
        const bool machineChanged = m_tracks[_track].machine != _parameters.machine;
        if(machineChanged && _track < m_away.size())
        {
            // The DSP2 keeps rendering the machine it last played (a word machine or GND-NS / GND-IM with a note behind it) until a note names another one.
            auto& away = m_away[_track];
            const auto previous = m_tracks[_track].machine;
            const bool cacheable = (isWordMachine(previous) && !isMmMachine(previous) && !isMdSampleMachine(previous) && !isInpMachine(previous)) ||
                                   previous == MachineType::MdGndNsCandidate || previous == MachineType::MdGndImCandidate;
            if(!away.valid && cacheable && m_voices[_track].gndKind == uint8_t(previous) && m_polyVoices[_track] <= 1)
            {
                away.valid = true;
                away.params = m_smoothedTracks[_track];
                away.params.machine = previous;
            }
            if(away.valid && away.params.machine == _parameters.machine) away.valid = false;   // back on the cached machine
        }
        const MmMachineCandidate::Raw mmBefore = m_tracks[_track].mdGndFamily.mm;
        const bool layeredBefore = m_tracks[_track].layers.layered();
        m_tracks[_track] = _parameters;
        m_trackConfigured[_track] = true;
        // The live LFO's machine words belonged to the previous machine.
        if(machineChanged) m_liveMachineMask[_track] = 0;
        if(_parameters.machine == MachineType::MdRamRecorderCandidate)
        {
            m_mdSample.reserveRecorders();
            m_mdSample.provisionRecordBuffer(_parameters.mdGndFamily.mdSample.recordBuffer, _parameters.mdGndFamily.mdSample.recordCapacity);   // control side; a no-op unless the host asked
        }
        updatePolyphony(_track, _parameters.polyphony);
        if(layeredBefore || _parameters.layers.layered())   // Layers track: layers that went away stop, the gains follow the fields (docs/MULTI.md)
        {
            for(auto& voice : m_pool) if(voice.source.active && voice.track == _track && voice.layer >= _parameters.layers.count) endPoolVoice(voice, true);
            refreshLayerTargets(_track, !layeredBefore);
        }
        // Explicit algorithm selection starts fresh on the next note; ordinary
        // frequency/envelope edits retain the selected source and its state.
        if(rawMachineChanged || (sourceModeChanged && _parameters.machine == MachineType::MdGndSinCandidate))
        {
            m_voices[_track].active = false;
            // Never replay a block rendered by the previous machine. Noise state and the
            // last-triggered machine are kept: assigning a machine alone does not re-seed.
            m_voices[_track].mdRawCursor = m_voices[_track].mdRawBlock.size();
        }
        // An INP machine runs without a note: a machine change assigns it at once (the original's machine init).
        if(machineChanged && isInpMachine(_parameters.machine)) m_voices[_track].gndKind = 0;
        syncInpVoice(_track);
        auto rawControl = [](float value, float fallback) {
            return std::isfinite(value) ? std::round(clamp(value, 0.0f, 127.0f)) : fallback;
        };
        m_tracks[_track].eqFrequency = rawControl(_parameters.eqFrequency, 64.0f);
        m_tracks[_track].eqGain = rawControl(_parameters.eqGain, 64.0f);
        auto& md = m_tracks[_track].mdTrack;
        md.amplitudeModDepth=rawControl(md.amplitudeModDepth, 0);
        md.amplitudeModRate=rawControl(md.amplitudeModRate, 0);
        md.filterFrequency=rawControl(md.filterFrequency, 0);
        md.filterWidth=rawControl(md.filterWidth, 127);
        md.filterResonance=rawControl(md.filterResonance, 0);
        md.rateReduction=rawControl(md.rateReduction, 0);
        md.drive=rawControl(md.drive, 0);
        auto& mix = m_tracks[_track].mdMixer;
        mix.volume=rawControl(mix.volume,100); mix.level=rawControl(mix.level,100);
        mix.pan=rawControl(mix.pan,64); mix.delaySend=rawControl(mix.delaySend,0);
        mix.reverbSend=rawControl(mix.reverbSend,0);
        auto& lfo = m_tracks[_track].mdLfo;
        lfo.destTrack = std::min<uint8_t>(lfo.destTrack, uint8_t(std::min(m_trackCount, trackGroupSize) - 1));   // group-local
        lfo.destParam = std::min<uint8_t>(lfo.destParam, MdControlPass::wordCount - 1);
        lfo.shape1 = std::min<uint8_t>(lfo.shape1, MdLfo::shapeCount - 1);
        lfo.shape2 = std::min<uint8_t>(lfo.shape2, MdLfo::shapeCount - 1);
        lfo.mode = std::min<uint8_t>(lfo.mode, 2);
        lfo.destLayer = std::min<uint8_t>(lfo.destLayer, uint8_t(maxLayers - 1));
        lfo.speed = rawControl(lfo.speed, 64); lfo.depth = rawControl(lfo.depth, 0); lfo.mix = rawControl(lfo.mix, 30);
        auto& extra = m_tracks[_track].fx;
        extra.insertType = std::min<uint8_t>(extra.insertType, 1);
        for(auto& value : extra.insert) value = fx::knob(value);
        extra.auxSend = fx::knob(extra.auxSend);
        for(auto& x : m_tracks[_track].mdExtraLfo)
        {
            x.destTrack = std::min<uint8_t>(x.destTrack, uint8_t(std::min(m_trackCount, trackGroupSize) - 1));
            if(x.destParam != MdExtraLfoParameters::noTarget) x.destParam = std::min<uint8_t>(x.destParam, MdControlPass::destParamCount - 1);
            x.shape1 = std::min<uint8_t>(x.shape1, MdLfo::shapeCount - 1);
            x.shape2 = std::min<uint8_t>(x.shape2, MdLfo::shapeCount - 1);
            x.mode = std::min<uint8_t>(x.mode, 2);
            x.destLayer = std::min<uint8_t>(x.destLayer, uint8_t(maxLayers - 1));
            x.sync = std::min<uint8_t>(x.sync, ExtraLfo::divisionCount - 1);
            x.slew = std::min<uint8_t>(x.slew, ExtraLfo::slewMax);
            x.type = std::min<uint8_t>(x.type, modTypeCount - 1);
            x.shape = std::min<uint8_t>(x.shape, mod::animator::shapeCount - 1);
            x.size = std::min<uint8_t>(x.size, mod::animator::sizeMax);
            x.rotation = std::min<uint16_t>(x.rotation, mod::animator::rotationMax);
            x.play = std::min<uint8_t>(x.play, x.type == uint8_t(ModType::Envelope) ? uint8_t(mod::envelope::retrigCount - 1) : x.type == uint8_t(ModType::Mseg) ? uint8_t(mod::mseg::retrigCount - 1) : x.type == uint8_t(ModType::Chaos) ? uint8_t(mod::chaos::retrigCount - 1) : uint8_t(mod::animator::Freeze));
            x.output = std::min<uint8_t>(x.output, 1);
            x.env.attack = std::min<uint8_t>(x.env.attack, 127); x.env.hold = std::min<uint8_t>(x.env.hold, 127); x.env.decay = std::min<uint8_t>(x.env.decay, 127);
            x.env.sustain = std::min<uint8_t>(x.env.sustain, 127); x.env.release = std::min<uint8_t>(x.env.release, 127); x.env.vel = std::min<uint8_t>(x.env.vel, 127);
            x.env.curve = int8_t(std::clamp<int>(x.env.curve, mod::envelope::curveMin, mod::envelope::curveMax));
            x.mseg = mod::mseg::sanitised(x.mseg);
            x.chaos = mod::chaos::sanitised(x.chaos);
            x.speed = rawControl(x.speed, 64); x.depth = rawControl(x.depth, 0); x.mix = rawControl(x.mix, 30);
            for(auto& t : x.more)
            {
                t.destTrack = std::min<uint8_t>(t.destTrack, uint8_t(std::min(m_trackCount, trackGroupSize) - 1));
                if(t.destParam != MdExtraLfoParameters::noTarget) t.destParam = std::min<uint8_t>(t.destParam, MdControlPass::destParamCount - 1);
                t.depth = int8_t(std::clamp<int>(t.depth, -127, 127));
                t.output = std::min<uint8_t>(t.output, 1);
                t.destLayer = std::min<uint8_t>(t.destLayer, uint8_t(maxLayers - 1));
            }
        }
        m_tracks[_track].stageBypass &= StageBypass::All;
        if(m_tracks[_track].stageOrder >= MdTrackBlockCandidate::orderCount) m_tracks[_track].stageOrder = 0;
        for(size_t k = 1; k < 4; ++k) m_tracks[_track].nodesBefore[k] = std::max(m_tracks[_track].nodesBefore[k], m_tracks[_track].nodesBefore[k - 1]);
        syncMmMod(m_tracks[_track]);
        m_runtimeTracks[_track] = m_tracks[_track];
        for(size_t parameter = 0; parameter < lockParameterCount; ++parameter)
            if(m_runtimeLockMasks[_track].test(parameter))
                setRuntimeParameterLock(_track, static_cast<LockParameter>(parameter), m_runtimeLockValues[_track][parameter], false);
        reapplyLiveMachine(_track);
        if(!machineChanged) mmPageEditReachesVoices(_track, mmBefore);
        beginTrackTransition(_track);
        updateMixerGates();
        return true;
    }

    uint32_t Engine::nonFiniteTotal() const
    {
        uint32_t total = m_nonFiniteMix.get();
        for(size_t track = 0; track < maxTrackCount; ++track) total += m_nonFinite[track].get();
        return total;
    }

    bool Engine::setTrackChain(const size_t _track, const std::array<float, 9>& _knobs)
    {
        if(!settledTrack(_track) || !trackConfigured(_track)) return false;
        for(const auto value : _knobs) if(!std::isfinite(value)) return false;
        const auto knob = [](const float v) { return std::round(clamp(v, 0.0f, 127.0f)); };
        auto& t = m_tracks[_track];
        t.mdTrack.amplitudeModDepth = knob(_knobs[0]); t.mdTrack.amplitudeModRate = knob(_knobs[1]);
        t.eqFrequency = knob(_knobs[2]); t.eqGain = knob(_knobs[3]);
        t.mdTrack.filterFrequency = knob(_knobs[4]); t.mdTrack.filterWidth = knob(_knobs[5]); t.mdTrack.filterResonance = knob(_knobs[6]);
        t.mdTrack.rateReduction = knob(_knobs[7]); t.mdTrack.drive = knob(_knobs[8]);
        // The runtime copy keeps a value held by a p-lock.
        auto& run = m_runtimeTracks[_track];
        const auto& locks = m_runtimeLockMasks[_track];
        const auto free = [&](LockParameter p) { return !locks.test(size_t(p)); };
        if(free(LockParameter::MdAmplitudeModDepth)) run.mdTrack.amplitudeModDepth = t.mdTrack.amplitudeModDepth;
        if(free(LockParameter::MdAmplitudeModRate)) run.mdTrack.amplitudeModRate = t.mdTrack.amplitudeModRate;
        if(free(LockParameter::EqFrequency)) run.eqFrequency = t.eqFrequency;
        if(free(LockParameter::EqGain)) run.eqGain = t.eqGain;
        if(free(LockParameter::MdFilterFrequency)) run.mdTrack.filterFrequency = t.mdTrack.filterFrequency;
        if(free(LockParameter::MdFilterWidth)) run.mdTrack.filterWidth = t.mdTrack.filterWidth;
        if(free(LockParameter::MdFilterResonance)) run.mdTrack.filterResonance = t.mdTrack.filterResonance;
        if(free(LockParameter::MdRateReduction)) run.mdTrack.rateReduction = t.mdTrack.rateReduction;
        if(free(LockParameter::MdDrive)) run.mdTrack.drive = t.mdTrack.drive;
        beginTrackTransition(_track);
        return true;
    }

    bool Engine::setTrackMixer(const size_t _track, const float _volume, const float _level, const float _pan,
                               const float _delaySend, const float _reverbSend)
    {
        if(!settledTrack(_track) || !trackConfigured(_track)) return false;
        const float values[5] = {_volume, _level, _pan, _delaySend, _reverbSend};
        for(const auto value : values) if(!std::isfinite(value)) return false;
        const auto knob = [](const float v) { return std::round(clamp(v, 0.0f, 127.0f)); };
        auto& mix = m_tracks[_track].mdMixer;
        mix.volume = knob(_volume); mix.level = knob(_level); mix.pan = knob(_pan); mix.delaySend = knob(_delaySend); mix.reverbSend = knob(_reverbSend);
        // The runtime copy keeps a value held by a p-lock; LEVEL has no lock.
        auto& run = m_runtimeTracks[_track].mdMixer;
        const auto& locks = m_runtimeLockMasks[_track];
        if(!locks.test(size_t(LockParameter::MdVolume))) run.volume = mix.volume;
        if(!locks.test(size_t(LockParameter::MdPan))) run.pan = mix.pan;
        if(!locks.test(size_t(LockParameter::MdDelaySend))) run.delaySend = mix.delaySend;
        if(!locks.test(size_t(LockParameter::MdReverbSend))) run.reverbSend = mix.reverbSend;
        run.level = mix.level;
        syncLiveMixerUi(_track);   // a UI fader edit: not the MD word smoother (TASKS 16)
        updateMdMixer(_track);
        if(isMmMachine(m_runtimeTracks[_track].machine)) updateMixerGates();   // the level counts for the FX machines that hear the track
        return true;
    }

    bool Engine::setTrackMuteSolo(const size_t _track, const bool _muted, const bool _solo)
    {
        if(!settledTrack(_track) || !trackConfigured(_track)) return false;
        m_tracks[_track].muted = m_runtimeTracks[_track].muted = _muted;
        m_tracks[_track].solo = m_runtimeTracks[_track].solo = _solo;
        updateMixerGates();
        return true;
    }

    const TrackParameters& Engine::trackParameters(const size_t _track) const
    {
        // no throw: exceptions are compiled out in the WASM worklet; an out-of-range track answers the defaults
        static const TrackParameters none{};
        if(_track >= m_trackCount) return none;
        return m_pendingTrack.test(_track) ? m_pendingTracks[_track] : m_tracks[_track];   // a new machine waiting for the bottom of its dip
    }

}
