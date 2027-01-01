// Engine, renderLiveBlock (the hot loop: voices, the chain and its idle rest, the graph), AUX and the extension effects (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;

    // ---- What takes the load (fnaCost.h): the voice family of a machine and its relative cost per block --------------------------------
    // The family is the web code's prefix (TRX, EFM, E12, P-I, MM, MI; everything else is "other"). The weights split the voice loop's time between the
    // awake tracks (the loop is per frame, so a track's own clock read would cost more than the voice) and are the units of the WebAssembly path
    // (ticks per awake track-block, fnaLiveBenchmark parts=1 machine=<name>).
    namespace
    {
        constexpr bool startsWith(const char* text, const char* prefix, const char stop)
        {
            if(!text) return false;
            while(*prefix) if(*text++ != *prefix++) return false;
            return *text == stop;
        }
        constexpr uint8_t voiceGroupOf(const char* web)
        {
            if(startsWith(web, "TRX", '-')) return cost::voiceTrx;
            if(startsWith(web, "EFM", '-')) return cost::voiceEfm;
            if(startsWith(web, "E12", '-')) return cost::voiceE12;
            if(startsWith(web, "PI", '-') || startsWith(web, "P-I", '-')) return cost::voicePi;
            if(startsWith(web, "MM", '-')) return cost::voiceMm;
            if(startsWith(web, "MI", '-') || startsWith(web, "RG", '-') || startsWith(web, "EL", '-')) return cost::voiceMi;
            return cost::voiceOther;
        }
        constexpr std::array<uint8_t, 256> buildVoiceGroups()
        {
            std::array<uint8_t, 256> g{};
            for(auto& v : g) v = cost::voiceOther;
            for(size_t i = 0; i < machineTable::rowCount; ++i) g[size_t(machineTable::table[i].type)] = voiceGroupOf(machineTable::table[i].web);
            return g;
        }
        constexpr std::array<uint8_t, 256> voiceGroups = buildVoiceGroups();
        // Ticks per awake track-block of one voice (the 32-frame block), by family.
        constexpr std::array<uint32_t, cost::partCount> voiceWeight = {0, 450, 340, 680, 1390, 4500, 4190, 330, 0, 0, 0, 0, 0, 0, 0};   // TRX EFM E12 P-I MM MI other
    }

    // ---- Rest below hearing (see Engine::setRestHoldFrames in fnaEngine.h) ------------------------------------------------------------------
    static_assert(mix::restFloorMix == Engine::restFloor * mix::wordToMix, "the track insert chains rest on the same floor as the tracks, at the mix level");
    Engine::Rest Engine::restOf(const MachineType machine)
    {
        if(isInpMachine(machine) || machine == MachineType::MdRamRecorderCandidate ||
           (machine >= MachineType::MdMmFxThruCandidate && machine <= MachineType::MdMmFxFlangerCandidate)) return Rest::Never;
        const auto* row = machineTable::row(machine);
        if(row && row->family == node::Family::Md && machine != MachineType::MdSamplePlayerCandidate) return Rest::Any;
        return Rest::Inactive;
    }

    // Whether the track may rest once its output has been quiet long enough: nothing of it is pending.
    bool Engine::restable(const size_t track) const
    {
        if(!m_liveBlockTrack[track] || m_trackTransitionRemaining[track] || int(track) == m_voiceLogTrack) return false;
        const auto& voice = m_voices[track];
        if(m_polyVoices[track] > 1) return !voice.active;   // a pool track: no voice left and no tail
        const bool awayValid = track < m_away.size() && m_away[track].valid;
        const auto& parameters = (!voice.active && awayValid) ? m_away[track].params : m_smoothedTracks[track];
        const auto rest = restOf(parameters.machine);
        if(rest == Rest::Never || (rest == Rest::Inactive && voice.active)) return false;
        if(m_monoStack[track].count) return false;   // a held note
        for(size_t i = 0; i < m_pendingNoteCount; ++i) if(m_pendingNotes[i].track == track) return false;
        return true;
    }

    // Block start: the resting tracks leave the per-frame loop. What the per-frame path would write for them (a zero into the chain input and the
    // Monomachine bus history) is written for the whole block at once; the history's readers (mmFxInput) only look at frames before the current one, so
    // writing the 32 words early changes no read, and a track that wakes inside the block overwrites its frames from then on. After mmHistory / liveBlock
    // blocks of the same writes the whole history and the chain input are zeros and nobody else writes them: the fill is skipped.
    // The per-frame voice loop's track list (see m_awake): all the routed tracks that are not at rest, in track order.
    void Engine::awakeRebuild()
    {
        m_awakeCount = 0;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            const bool in = m_liveBlockTrack[track] && !m_trackRest[track];
            m_awakeIn[track] = in;
            if(in) m_awake[m_awakeCount++] = uint16_t(track);
        }
        ++m_awakeVersion;
    }

    // One track's membership after its route or its rest changed inside a block (an insert or a remove that keeps the order).
    void Engine::awakeSync(const size_t track)
    {
        if(track >= m_trackCount) return;
        const bool in = m_liveBlockTrack[track] && !m_trackRest[track];
        if(in == (m_awakeIn[track] != 0)) return;
        m_awakeIn[track] = in;
        size_t at = 0;
        while(at < m_awakeCount && m_awake[at] < track) ++at;
        if(in)
        {
            for(size_t i = m_awakeCount++; i > at; --i) m_awake[i] = m_awake[i - 1];
            m_awake[at] = uint16_t(track);
        }
        else
        {
            for(size_t i = at; i + 1 < m_awakeCount; ++i) m_awake[i] = m_awake[i + 1];
            --m_awakeCount;
        }
        ++m_awakeVersion;
    }

    // Whether a resting track's per-frame gate step would change anything: the mixer gate's ramp is running, or one Monomachine bus gate step moves the gate's bits.
    // If one step leaves the bits as they were, the next one starts from the same state and does the same: the gate stands still for all the frames.
    bool Engine::restGateMoves(const size_t track) const
    {
        if(m_mixerGates[track].remaining) return true;
        const float gate = m_mmBusGate[track], step = 1.0f / 220.0f;
        const float next = gate + std::clamp(m_mmBusTarget[track] - gate, -step, step);
        return std::memcmp(&gate, &next, sizeof(float)) != 0;
    }

    // After the events of a frame: a resting track whose gates now move (a mute or a send change landed on it) takes the per-frame step from this frame on. The frames
    // before this one were written as they stood, which is what the per-frame step would have written (nothing moved until now).
    void Engine::restRecheckGates()
    {
        for(size_t i = 0; i < m_restCount; ++i)
        {
            const size_t track = m_restList[i];
            if(!m_restIsDyn[track] && restGateMoves(track)) { m_restIsDyn[track] = 1; m_restDyn[m_restDynCount++] = uint16_t(track); }
        }
    }

    void Engine::restBlockStart()
    {
        m_restCount = 0;
        m_restDynCount = 0;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_trackRest[track]) { m_restZeroRun[track] = 0; continue; }
            if(!m_liveBlockTrack[track] || int(track) == m_voiceLogTrack) { m_trackRest[track] = 0; m_restQuiet[track] = 0; m_restZeroRun[track] = 0; continue; }
            const uint8_t zeroRun = m_restZeroRun[track];
            m_restZeroRun[track] = zeroRun < 255 ? uint8_t(zeroRun + 1) : zeroRun;
            m_restList[m_restCount++] = uint16_t(track);
            m_restIsDyn[track] = 0;
            if(restGateMoves(track)) { m_restIsDyn[track] = 1; m_restDyn[m_restDynCount++] = uint16_t(track); }
            else m_liveGate[track].fill(m_mixerGates[track].value);   // both gates stand still for the block: every frame's record is the same value
            if(zeroRun * liveBlock < mmHistory + liveBlock)
            {
                m_liveIn[track][0].fill(0.0f);
                m_liveIn[track][1].fill(0.0f);
                for(size_t f = 0; f < liveBlock; ++f)
                {
                    m_mmHistLeft[track][(m_frame + f) & (mmHistory - 1)] = 0;
                    m_mmHistRight[track][(m_frame + f) & (mmHistory - 1)] = 0;
                }
            }
            m_mmStereoSum[track] = {};
            m_liveRecovered[track] = true;
        }
        m_restSkipped += m_restCount;
        awakeRebuild();
    }

    // The two gate steps of the resting per-frame path (mmPushStereo's bus gate, the mixer gate and its per-frame record), for frame f of the block.
    void Engine::restGateStep(const size_t f)
    {
        for(size_t i = 0; i < m_restDynCount; ++i)
        {
            const size_t track = m_restDyn[i];
            mmBusGateStep(track);
            auto& gate = m_mixerGates[track];
            if(gate.remaining) { approach(gate.value, gate.target, gate.remaining); --gate.remaining; }
            m_liveGate[track][f] = gate.value;
        }
    }

    // An event addressed to the track (or a note started on it by another track's trigger) wakes it at the current frame: it rejoins the per-frame loop
    // from this frame on, with its voice and chain as the rest left them, and its chain runs again at the end of the block. Idempotent and cheap for an
    // awake track.
    void Engine::wakeTrack(const size_t track)
    {
        if(track >= m_trackCount) return;
        m_restQuiet[track] = 0;   // a note starts the quiet second again, also on a track not at rest yet: its sound comes out a block or two later
        if(!m_trackRest[track]) return;
        m_trackRest[track] = 0;
        m_restZeroRun[track] = 0;
        awakeSync(track);
        for(size_t i = 0; i < m_restCount; ++i)
            if(m_restList[i] == track) { m_restList[i] = m_restList[--m_restCount]; --m_restSkipped; break; }
        if(m_restIsDyn[track])
        {
            m_restIsDyn[track] = 0;
            for(size_t i = 0; i < m_restDynCount; ++i)
                if(m_restDyn[i] == track) { m_restDyn[i] = m_restDyn[--m_restDynCount]; break; }
        }
    }

    void Engine::dropTrack(const size_t track)
    {
        if(track >= m_trackCount || trackDropping(track) || !trackWorks(track)) return;
        monoClear(track);
        m_drop[track].phase = Drop::Falls;
    }

    // The gain of this block, before the track is mixed: from `gain` to `next`.
    void Engine::dropStep(const size_t track)
    {
        auto& d = m_drop[track];
        d.gain = d.next;
        switch(d.phase)
        {
        case Drop::None: return;
        case Drop::Returns:
            if(d.gain >= 1.0f) d = {};
            else d.next = std::min(1.0f, d.gain + float(liveBlock) / float(dropBackFrames));
            return;
        case Drop::Falls:
            if(d.gain > 0.0f) { d.next = std::max(0.0f, d.gain - float(liveBlock) / float(dropFrames)); return; }
            m_voices[track].active = false;
            if(m_voices[track].holdsMm()) m_voices[track].mdMm().cut();
            d.phase = Drop::Rings;
            d.frames = 0;
            return;
        case Drop::Rings:
            if((d.frames += uint32_t(liveBlock)) < dropRingFrames || !restable(track)) return;
            m_trackRest[track] = 1;   // from the next block on, as in restEndBlock
            m_restZeroRun[track] = 0;
            m_mixGraph.sleepTrackInserts(track);
            return;   // still at 0 in this block; the resting track's silent block ends it, or a new note
        }
    }

    void Engine::dropApply(const size_t track, float* const left, float* const right, const size_t begin, const size_t end) const
    {
        const auto& d = m_drop[track];
        if(d.phase == Drop::None) return;
        const float step = (d.next - d.gain) / float(liveBlock);
        for(size_t f = begin; f < end; ++f)
        {
            const float g = d.gain + step * float(f + 1);
            left[f] *= g;
            if(right) right[f] *= g;
        }
    }

    // Block end: a track whose chain output stayed under restFloor for restHoldFrames and that has nothing pending rests from the next block on.
    void Engine::restEndBlock()
    {
        if(m_restHoldFrames == 0) return;
        for(size_t i = 0; i < m_awakeCount; ++i)
        {
            const size_t track = m_awake[i];
            const auto& out = m_liveOut[track][0];
            float peak = 0.0f;
            for(size_t f = 0; f < liveBlock; ++f) peak = std::max(peak, std::fabs(out[f]));
            if(!(peak < restFloor)) { m_restQuiet[track] = 0; continue; }   // a non-finite block keeps the track awake
            if(m_restQuiet[track] < UINT32_MAX - liveBlock) m_restQuiet[track] += liveBlock;
            if(m_restQuiet[track] < m_restHoldFrames || !restable(track)) continue;
            m_trackRest[track] = 1;
            m_restZeroRun[track] = 0;
        }
    }

    // One internal block: the tracks (internal rate) handed straight to the mix (R2, docs/HOSTING.md (Project rate: the any-rate mixer (R0-R6))): the same statements in the same order as
    // the one function this was, so the output is the same to the bit. A Session at another project rate runs the two halves on its own schedule with
    // converters between them.
    bool Engine::renderLiveBlock(const std::array<float*,MixerCandidate::BusCount>& outputs,
                                 const Event* events, const size_t eventCount)
    {
        for(auto output : outputs) if(!output) return false;
        if(!renderTracks(events, eventCount)) return false;
        std::array<const float*, maxTrackCount> inputs{};
        for(size_t track = 0; track < m_trackCount; ++track) inputs[track] = m_trackSignal[track].data();
        return mixBlock(inputs.data(), outputs);
    }

    // Source noise of the tracks whose source does not run through a Monomachine chain cell (docs/MODULAR-CHAIN.md "Source noise"): the noise is added to the 32 frames of the
    // chain input, so the track chain's AM, EQ, filter, colour and the inserts after it shape it. The follower listens to the source before the noise; Follow 127 holds
    // the noise for as long as the track has a sounding or held voice. Noise 0 (and a smoothed gain that has died away) leaves the block untouched, bit for bit.
    void Engine::renderSourceNoise()
    {
        static_assert(liveBlock <= SourceNoise::maxBlock, "the noise renders a whole internal block at once");
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_liveBlockTrack[track]) continue;
            const auto& parameters = m_smoothedTracks[track];
            const auto& wanted = parameters.mdGndFamily.mm.noise;
            auto& noise = m_srcNoise[track];
            if(wanted.amount == 0 && !noise.active()) continue;
            if(hasMmChain(parameters.machine) || m_trackRest[track]) continue;
            noise.set(wanted);
            if(!noise.active()) continue;
            auto& in = m_liveIn[track];
            std::array<float, liveBlock> add;
            const bool held = m_voices[track].active || m_monoStack[track].count != 0 || poolVoiceCount(track) != 0;
            noise.block(in[0].data(), in[1].data(), add.data(), liveBlock, held, SourceNoise::mdNominalPeak);
            for(size_t f = 0; f < liveBlock; ++f) { in[0][f] += add[f]; in[1][f] += add[f]; }
        }
    }

    // The internal half: events, voices, the recovered track chains and the extension effects of one 32-frame internal block, ending in
    // trackSignal(t) (the track's dry signal after chain, level gate and inversion; what the mix graph takes).
    bool Engine::renderTracks(const Event* events, const size_t eventCount)
    {
        if(!m_liveMode || m_frame % liveBlock) return false;
        if(eventCount && !events) return false;
        for(size_t i = 0; i < eventCount; ++i)
            if((events[i].type != Event::Type::AllNotesOff && events[i].track >= m_trackCount) ||
               (i && events[i].frame < events[i-1].frame)) return false;
        FNA_LAP_BEGIN(lap);
        cost::Lap spent(&m_cost);   // what takes the load
        m_voiceLogCount = 0;
        if(m_voiceLogAssign && m_voiceLogTrack >= 0) { m_voiceLogAssign = false; logVoice(m_runtimeTracks[size_t(m_voiceLogTrack)], 2, true, true); m_voiceLog[m_voiceLogCount - 1].frame = 0; }
        m_restCount = m_restDynCount = 0;   // the last block's rest list is done with (a wake from here on only clears the flag)
        FNA_LAP(lap, evSetup);
        applyPendingTracks();   // Roll declick: a new machine lands at the bottom of its dip, before this block's first frame
        applyLiveEdits(m_frame);
        FNA_LAP(lap, evEdits);
        m_liveClock.beginBlock(m_frame);
        applyNodeModulation();   // C4: a live target of a free node's knob plays on the node's processor
        msegRampBlock();   // TASKS 17: the MSEG-moved words ramp over a control tick instead of stepping
        for(size_t track = 0; track < m_trackCount; ++track) if(m_liveBlockTrack[track]) readLiveWords(track);
        for(size_t track = 0; track < m_trackCount; ++track)
            if(m_liveBlockTrack[track] && m_tracks[track].layers.layered()) updateLayerLanes(track);   // Layers track: the lanes' words, their mods, the layer gains' targets
        FNA_LAP(lap, evWords);
        m_liveCapture = m_liveDefer = true;
        m_liveMixerCount = 0;
        for(size_t track = 0; track < m_trackCount; ++track) liveMixerFromWriter(track);
        reinit(m_liveRecovered);
        FNA_LAP(lap, evMixerWords);
        fxBeginBlock();
        ampBeginBlock();   // 11c: the Amp envelope nodes of the block (pooled or not, their MSEG source)
        nodeMacroBlock();   // 11d: the Layers macros' share of the node knobs
        FNA_LAP(lap, evFxBegin);
        if(m_bendAny) advanceBend();   // MIDI bend glide (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)): only while a track bends
        applyDueNotes(m_frame);
        if(m_moAny) midiOutDue(m_frame + liveBlock);
        restBlockStart();   // the resting tracks leave the per-frame loop (m_trackRest)
        for(size_t track = 0; track < m_trackCount; ++track)   // Layers track: the lane inputs start the block silent, the gains held (the voices of the frames write over them)
        {
            if(!m_liveBlockTrack[track] || !m_tracks[track].layers.layered()) continue;
            auto& st = m_layerState[track];
            for(size_t l = 0; l < maxLayers; ++l)
            {
                st.frameGain[l][0].fill(st.gainL[l]);
                st.frameGain[l][1].fill(st.gainR[l]);
                if(l != 0) for(auto& channel : m_layerLanes[track][l - 1].in) channel.fill(0.0f);
            }
        }
        size_t nextEvent = 0;
        FNA_LAP(lap, evSetup);
        spent.to(cost::session, 1 + uint32_t(std::min<size_t>(eventCount, 16)));
        if(spent.live() && spent.meter()->units()) m_cost.addPart(cost::session, uint64_t(m_trackCount) * cost::trackLoopTicks);
        for(size_t f = 0; f < liveBlock; ++f, ++m_frame)
        {
            pushInputFrame();
            m_liveFrame = uint8_t(f);
            bool touched = false;
            while(nextEvent < eventCount && events[nextEvent].frame <= m_frame)
            {
                m_liveInEvent = true;
                const auto& applied = events[nextEvent++];
                if(m_restCount)   // rest below hearing: an event addressed to a resting track wakes it on this frame (a kit load wakes every track)
                {
                    if(applied.type == Event::Type::KitLoad) for(size_t t = 0; t < m_trackCount; ++t) wakeTrack(t);
                    else if(applied.type != Event::Type::AllNotesOff && applied.type != Event::Type::Tick) wakeTrack(applied.track);
                }
                applyEvent(applied);
                m_liveInEvent = false;
                if(applied.type == Event::Type::ResetTrackParameters || applied.type == Event::Type::SetParameterLock)
                    fxNoteEdit(applied.track, f);
                touched = true;
            }
            if(m_mmPolyPending) { m_liveInEvent = true; servicePolyStarts(); m_liveInEvent = false; touched = true; }   // the Monomachine POLY notes whose frame offset is due
            if(m_midiTrigMask) flushMidiTrigs();   // the MID tracks that trigged in this frame go out together
            (void)touched;
            if(m_restCount) { if(touched) restRecheckGates(); restGateStep(f); }
            for(size_t i = 0; i < m_awakeCount; ++i)   // the routed tracks that are not at rest, in track order (a track woken or routed in the loop joins the walk from the next one on)
            {
                const size_t track = m_awake[i];
                m_mmStereoSum[track] = {};
                const uint32_t version = m_awakeVersion;
                renderVoice(track);
                mmPushStereo(track);
                auto& gate = m_mixerGates[track];
                if(gate.remaining) { approach(gate.value, gate.target, gate.remaining); --gate.remaining; }
                m_liveRecovered[track] = true;
                m_liveGate[track][f] = gate.value;
                if(version != m_awakeVersion)   // the list changed under this track: carry on after it
                {
                    i = 0;
                    while(i < m_awakeCount && m_awake[i] <= track) ++i;
                    --i;   // wraps for 0, the loop's ++ brings it back
                }
            }
        }
        idleMm();   // the silent Monomachine voices, their machine and its control
        renderPolyChains();   // Para / Poly: one track chain over the summed voices of each such track (docs/POLYPHONY-AUDIT-2026-10-31.md section 8)
        renderSourceNoise();   // source noise into the chain input (before the chain); nothing runs at Noise 0
        m_liveCapture = m_liveDefer = false;
        FNA_LAP(lap, evVoices);
        if(spent.live())
        {   // the voice loop's time, split between the events it applied (events and control) and the families and tracks that were not at rest (weights above).
            // The loop walks only the awake tracks (since 2026-10-28): charging it a pass over every prepared track filed about a third of the voices under
            // "Events and meters" on a 128-track desktop engine (the labelling bug of 2026-11-01).
            uint64_t loop = uint64_t(std::min<size_t>(eventCount, 64)) * cost::eventTicks;
            uint64_t weights = loop;
            // a CIRCUIT data row weighs what it was measured to cost (fnaKnobLaws circuitlib); every other voice its family's weight
            const auto weightOf = [this](const size_t track) -> uint64_t {
                const auto& p = m_smoothedTracks[track];
                if(p.machine == MachineType::MdCircuitCandidate) { const uint32_t w = CircuitCandidate::costWeightOf(p.mdGndFamily.circuit); if(w > 0) return w; }
                return voiceWeight[voiceGroups[size_t(p.machine)]];
            };
            for(size_t i = 0; i < m_awakeCount; ++i) weights += weightOf(m_awake[i]);
            if(weights == 0) weights = loop = 1;
            const uint64_t all = spent.spend(weights);
            m_cost.addPart(cost::session, all * loop / weights);
            for(size_t i = 0; i < m_awakeCount; ++i)
            {
                const size_t track = m_awake[i];
                const auto group = voiceGroups[size_t(m_smoothedTracks[track].machine)];
                const uint64_t share = all * weightOf(track) / weights;
                m_cost.addPart(group, share);
                m_cost.addTrack(track, share);
            }
        }

        uint32_t chainsAtRest = 0;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_liveBlockTrack[track]) continue;
            do   // (a Layers track goes on to its layer lanes below; the breaks are the continues of the plain chain)
            {
            auto& out = m_liveOut[track];
            auto& chain = m_analysisMdTrackBlock[track];
            // K4: a bypassed stage is skipped, not zeroed. A changed mask resets stages (applied at rest too, so the next block the track plays has it).
            if(chain.bypass() != uint8_t(m_tracks[track].stageBypass & MdTrackBlockCandidate::bypassAll)) chain.setBypass(m_tracks[track].stageBypass);
            // Modular chain C5: a new stage order is made where the signal is 0 (the bottom of the 10 ms dip, mixBlock holds the gain at 0 to the end of that block); a track that is not playing takes it at once.
            {
                auto& dip = m_chainDip[track];
                const uint8_t wantOrder = m_tracks[track].stageOrder;
                if(dip.phase == 3) { chain.setOrder(wantOrder); dip.phase = 2; dip.position = 0; }
                else if(chain.order() != wantOrder)
                {
                    if(dip.phase == 0 && !m_trackPlayed.test(track)) chain.setOrder(wantOrder);
                    else if(dip.phase != 1) dip = ChainDip{ dip.phase == 2 ? chainDipFrames() - std::min(dip.position, chainDipFrames()) : 0u, 1 };   // an edit during the way back up turns round at the same gain
                }
            }
            // Rest below hearing: the chain of a resting track is skipped with its state as it is; only the AM and SRR counters run on through the silence
            // (advanced, not computed), as the hardware's do. The chain alone rests the same way under an awake voice whose output does not pass through it
            // (a Monomachine or own voice on the bus): its input and output under the floor for the hold, awake again the block its input rises.
            if(m_trackRest[track]) { chain.advanceIdle(liveBlock); out = {}; ++chainsAtRest; break; }
            // A Monomachine has its own chain, all of it in the voice. The Machinedrum's would make it mono and dull the top (4 dB at 16 kHz).
            if(isMmMachine(m_runtimeTracks[track].machine) && m_polyVoices[track] <= 1)
            {
                out = m_liveIn[track];
                break;
            }
            float inPeak = 0.0f;
            if(m_restHoldFrames != 0)
            {
                const auto& in = m_liveIn[track];
                for(size_t f = 0; f < liveBlock; ++f) inPeak = std::max(inPeak, std::max(std::fabs(in[0][f]), std::fabs(in[1][f])));
                if(m_chainRest[track])
                {
                    if(inPeak < restFloor) { chain.advanceIdle(liveBlock); out = {}; ++chainsAtRest; break; }
                    m_chainRest[track] = 0;
                    m_chainQuiet[track] = 0;
                }
            }
            hookChain(chain, track, 0);   // 11b: the effect nodes placed among the stages
            if(!chain.processBlock(m_liveIn[track][0].data(), m_liveIn[track][1].data(), out[0].data(), out[1].data(), &m_generatedWave))
                out = {};
            if(m_restHoldFrames != 0)
            {
                float outPeak = 0.0f;
                for(size_t f = 0; f < liveBlock; ++f) outPeak = std::max(outPeak, std::max(std::fabs(out[0][f]), std::fabs(out[1][f])));
                if(inPeak < restFloor && outPeak < restFloor)
                {
                    if(m_chainQuiet[track] < UINT32_MAX - liveBlock) m_chainQuiet[track] += liveBlock;
                    if(m_chainQuiet[track] >= m_restHoldFrames) m_chainRest[track] = 1;
                }
                else m_chainQuiet[track] = 0;
            }
            spent.toTrack(cost::chains, track);   // a chain that ran (the ones at rest are charged together below)
            } while(false);
            if(m_tracks[track].layers.layered()) renderLayerLanes(track);
        }
        if(spent.live() && spent.meter()->units()) m_cost.addPart(cost::chains, uint64_t(chainsAtRest) * cost::restChainTicks);

        FNA_LAP(lap, evTrackChain);
        TrackMask restSilent;   // resting tracks whose chain output is exactly zero and whose fx has nothing to do: fxProcessTrack would return at once, the handover would be 0 x gate
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!(m_liveBlockTrack[track] && m_liveRecovered[track])) continue;
            const auto& post = m_fxPost[track];
            if(m_trackRest[track] && !post.active && post.auxAmt <= 0 && m_fxEditCount == 0) { m_fxAuxTrack[track] = false; restSilent.set(track); continue; }   // fxProcessTrack's own early return
            fxProcessTrack(track);
        }
        // The handover signal: a non-finite sample is silence and a count; the graph itself has no clamp (the range is a guard for a runaway voice).
        // The inversion is a mixer control (a per-segment update can flip it inside the block), so mixBlock applies it per segment.
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_liveRecovered[track]) continue;
            auto& signal = m_trackSignal[track];
            if(restSilent.test(track))
            {   // a resting chain wrote exact zeros and the gate is in [0, 1]: the handover is +0 on every frame, already in place after the first such block
                if(!m_signalZero.test(track)) { signal.fill(0.0f); m_trackSignalR[track].fill(0.0f); m_signalZero.set(track); }
                continue;
            }
            m_signalZero.clear(track);
            const auto& chainOut = m_liveOut[track][0];
            const auto& gate = m_liveGate[track];
            for(size_t f = 0; f < liveBlock; ++f) signal[f] = finiteClamp(chainOut[f], -mixGuard, mixGuard, m_nonFinite[track]) * gate[f];
            if(m_tracks[track].layers.layered() || circuitStereo(track) || isMmMachine(m_runtimeTracks[track].machine))   // Layers track: the right channel travels too (the layers' pan); P12c: a stereo CIRCUIT track
            {
                const auto& chainRight = m_liveOut[track][1];
                auto& signalRight = m_trackSignalR[track];
                for(size_t f = 0; f < liveBlock; ++f) signalRight[f] = finiteClamp(chainRight[f], -mixGuard, mixGuard, m_nonFinite[track]) * gate[f];
                m_trackStereoIn.set(track);
            }
            else if(m_trackStereoIn.test(track)) m_trackStereoIn.clear(track);
        }
        restEndBlock();   // rest below hearing: who rests from the next block on
        FNA_LAP(lap, evTrackFx);
        if(spent.live())
        {
            uint32_t awake = 0, resting = 0;
            for(size_t track = 0; track < m_trackCount; ++track)
                if(m_liveRecovered[track]) { if(restSilent.test(track)) ++resting; else ++awake; }
            spent.toTicks(cost::trackFx, uint64_t(awake) * cost::unitTicks[cost::trackFx] + uint64_t(resting) * cost::restFxTicks);
        }
        m_inputRemaining = 0;
        return true;
    }

    // ---- every stage swappable (docs/MODULAR-CHAIN.md 11b) ----
    // The effect nodes a chain runs among its stages: the range [first, last) of the owner's list, on the block's own samples at the word scale, lifted to the mix level the
    // kinds are calibrated for (x wordToMix: a power of two, exact both ways) and back. Both channels run as a pair.
    void Engine::runChainNodes(void* const context, const uint8_t first, const uint8_t last, float* const left, float* const right)
    {
        const auto& hook = *static_cast<const NodeHook*>(context);
        for(size_t f = 0; f < liveBlock; ++f) { left[f] *= mix::wordToMix; right[f] *= mix::wordToMix; }
        hook.engine->m_mixGraph.processTrackInserts(hook.list, left, liveBlock, 0, right, first, last == 255 ? SIZE_MAX : size_t(last));
        for(size_t f = 0; f < liveBlock; ++f) { left[f] *= mix::mixToWord; right[f] *= mix::mixToWord; }
    }
    // The split of a chain: a normal track's runs only the nodes placed before a stage (its later nodes stay in the mix graph); a layer lane, and layer 1 of a Layers
    // track, run their whole list, the nodes after the last stage too (end 255), since the layers meet before the strip. A chain with no node among its stages keeps the plain path.
    void Engine::hookChain(MdTrackBlockCandidate& chain, const size_t track, const size_t layer)
    {
        const auto& record = layer == 0 ? m_tracks[track] : m_layerParams[track][layer - 1];
        MdTrackBlockCandidate::Split split;
        split.before = record.nodesBefore;
        const size_t list = m_mixGraph.laneIndex(track, layer);
        if((layer != 0 || m_tracks[track].layers.layered()) && m_mixGraph.hasTrackInserts(list)) split.end = 255;   // a Layers track: layer 1's nodes shape layer 1 only, inside its chain
        auto& hook = m_nodeHooks[track * maxLayers + layer];
        hook.engine = this;
        hook.list = uint16_t(list);
        chain.setInsertHook(&Engine::runChainNodes, &hook);
        chain.setSplit(split);
    }

    // Layers track (docs/MULTI.md): after the track's own chain (layer 1) the block's layers meet. Layer 1's chain output goes through its layer gain; each lane
    // (layers 2..4) runs its own chain over its bus, then its layer gain, and joins the sum. A resting track or a lane whose chain input and output stayed under the
    // floor for the hold advances its chain idle (as a normal track's chain does) and adds nothing. The result is the track's chain output (m_liveOut) for the
    // rest of the block route: level gate, handover pair, strip.
    void Engine::renderLayerLanes(const size_t track)
    {
        auto& st = m_layerState[track];
        auto& out = m_liveOut[track];
        const size_t count = std::min<size_t>(m_tracks[track].layers.count, maxLayers);
        for(size_t f = 0; f < liveBlock; ++f) { out[0][f] *= st.frameGain[0][0][f]; out[1][f] *= st.frameGain[0][1][f]; }
        for(size_t l = 1; l < count; ++l)
        {
            auto& lane = m_layerLanes[track][l - 1];
            if(!lane.live) continue;
            // 11b: each layer has its own chain layout (its record's stage bypass, order and node split; a change of a playing track lands at the bottom of the track's dip)
            const auto& record = m_layerParams[track][l - 1];
            if(lane.chain.bypass() != uint8_t(record.stageBypass & MdTrackBlockCandidate::bypassAll)) lane.chain.setBypass(record.stageBypass);
            if(lane.chain.order() != record.stageOrder) lane.chain.setOrder(record.stageOrder);
            hookChain(lane.chain, track, l);
            if(m_trackRest[track]) { lane.chain.advanceIdle(liveBlock); continue; }
            float inPeak = 0.0f;
            if(m_restHoldFrames != 0)
            {
                for(size_t f = 0; f < liveBlock; ++f) inPeak = std::max(inPeak, std::max(std::fabs(lane.in[0][f]), std::fabs(lane.in[1][f])));
                if(lane.chainRest)
                {
                    if(inPeak < restFloor) { lane.chain.advanceIdle(liveBlock); continue; }
                    lane.chainRest = false;
                    lane.quiet = 0;
                }
            }
            if(!lane.chain.processBlock(lane.in[0].data(), lane.in[1].data(), lane.out[0].data(), lane.out[1].data(), &m_generatedWave))
                lane.out = {};
            if(m_restHoldFrames != 0)
            {
                float outPeak = 0.0f;
                for(size_t f = 0; f < liveBlock; ++f) outPeak = std::max(outPeak, std::max(std::fabs(lane.out[0][f]), std::fabs(lane.out[1][f])));
                if(inPeak < restFloor && outPeak < restFloor)
                {
                    if(lane.quiet < UINT32_MAX - liveBlock) lane.quiet += liveBlock;
                    if(lane.quiet >= m_restHoldFrames) lane.chainRest = true;
                }
                else lane.quiet = 0;
            }
            for(size_t f = 0; f < liveBlock; ++f)
            {
                out[0][f] += lane.out[0][f] * st.frameGain[l][0][f];
                out[1][f] += lane.out[1][f] * st.frameGain[l][1][f];
            }
        }
    }

    // The project half: the float mix graph over one 32-frame block of per-track inputs (trackSignal(t) at 44.1, or the converted signal at the project
    // rate), the buses, returns, master tail and the AUX effect into the six outputs.
    bool Engine::mixBlock(const float* const* inputs, const std::array<float*, MixerCandidate::BusCount>& outputs, const float* const* inputsRight)
    {
        if(!m_liveMode || !inputs) return false;
        for(auto output : outputs) if(!output) return false;
        FNA_LAP_BEGIN(lap);
        m_mixGraph.setCost(&m_cost);
        cost::Lap spent(&m_cost);   // what takes the load: each awake track's strip, inserts and mix
        for(auto output : outputs) std::fill_n(output, liveBlock, 0.0f);   // the recovered mixer adds into the six buses

        // Only the tap blocks written this block or the last one are cleared (review #27, 2026-11-01: the whole 128-track, 32 KB bank was cleared
        // whenever one tap was set); an untapped block is cleared once after its tap ends and stays zero, as before.
        {
            TrackMask clear = m_tapMask;
            clear |= m_tapDirty;
            m_tapDirty = m_tapMask;
            for(size_t i = 0; i < TrackMask::words; ++i)
                for(uint64_t bits = clear.w[i]; bits; bits &= bits - 1)
                    for(auto& channel : m_tapOut[i * 64 + size_t(lowestBit64(bits))]) channel.fill(0.0f);
        }
        m_meterPeak.fill(0.0f);
        m_meterSq.fill(0.0f);

        // The float mix graph, track-major (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 2). A control change that landed at frame f is applied in front of
        // mixer frame f, so a track runs in segments between its updates. Per-track chains through the update list, in frame order.
        m_liveMixerHead.fill(-1);
        for(size_t i = m_liveMixerCount; i-- > 0;)
        {
            const auto track = m_liveMixer[i].track;
            m_liveMixerNext[i] = m_liveMixerHead[track];
            m_liveMixerHead[track] = int16_t(i);
        }
        MixGraph::Outputs graphOut{};
        for(size_t bus = 0; bus < graphOut.size(); ++bus) graphOut[bus] = outputs[bus];
        std::array<float, liveBlock> signal, signalR;   // signalR: the right channel of a stereo insert chain (MixGraph::trackInsertsStereo)
        m_mixGraph.setTrigFeed(m_fxTrigBits.data(), m_fxTrigVel[0].data(), maxTrackCount, m_fxOffBits.data(), m_ampNoted.data());   // G7: the Duck inserts read this block's triggers
        m_mixGraph.beginBlock();
        const bool listening = m_listen.listening();
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_liveRecovered[track])
            {
                // never rendered this block: only the control updates have to land
                for(int i = m_liveMixerHead[track]; i >= 0; i = m_liveMixerNext[i]) applyLiveMixerUpdate(m_liveMixer[i]);
                m_mixGraph.clearTrackKey(track, liveBlock, 0);   // CAP5
                if(m_chainDip[track].phase != 0) { applyChainEdits(track); applyLayerLayouts(track); m_chainDip[track] = ChainDip{}; }   // nothing is playing: the edits land at once
                settledTrack(track);   // and a waiting machine (Roll declick)
                m_trackPlayed.reset(track);
                if(m_print.armed && m_print.kind == 0 && m_print.index == track) { for(auto& channel : m_printTrack) channel.fill(0.0f); printAppend(m_printTrack[0].data(), m_printTrack[1].data()); }
                continue;
            }
            const bool tapped = m_tapMask.test(track);
            if(m_signalZero.test(track) && inputs[track] == m_trackSignal[track].data() && m_liveMixerHead[track] < 0 && m_chainDip[track].phase == 0 && !tapped && !listening && !(m_print.armed && m_print.kind == 0 && m_print.index == track) &&
               !m_mixGraph.trackTail(track))
            {   // a resting track's silent block (exact zeros in, no control update, no dip, no tap, no encoder or insert tail): the asleep segment of the loop below, without its 32-frame scan
                m_mixGraph.skip(track, liveBlock);
                m_mixGraph.clearTrackKey(track, liveBlock, 0);
                if(!m_strips[track].flat()) { m_strips[track].reset(); m_stripsR[track].reset(); }
                m_mixGraph.sleepTrackInserts(track);
                m_drop[track] = {};
                m_trackPlayed.set(track, false);
                m_meterPeak[track] = 0.0f;
                m_meterSq[track] = 0.0f;
                if(spent.live() && spent.meter()->units()) spent.toTicks(cost::trackMix, cost::restMixTicks);
                continue;
            }
            dropStep(track);
            MixGraph::Side side;
            const bool printed = m_print.armed && m_print.kind == 0 && m_print.index == track;
            if(printed) for(auto& channel : m_printTrack) channel.fill(0.0f);
            if(tapped) { side.tapLeft = m_tapOut[track][0].data(); side.tapRight = m_tapOut[track][1].data(); side.remove = m_tapRemove.test(track); }
            else if(printed) { side.tapLeft = m_printTrack[0].data(); side.tapRight = m_printTrack[1].data(); }   // print to slot: the dry tap into its scratch block
            else if(listening)   // Level tracks listening: the same dry tap, into a scratch block (an asleep segment leaves it silent)
            {
                for(auto& channel : m_listenTap) channel.fill(0.0f);
                side.tapLeft = m_listenTap[0].data(); side.tapRight = m_listenTap[1].data();
            }
            if(m_fxAuxTrack[track] && m_fxAuxSends)
            {
                side.auxLeft = m_auxIn[0].data(); side.auxRight = m_auxIn[1].data(); side.auxAmount = m_fxAuxAmt[track].data();
            }
            float peak = 0.0f, squares = 0.0f;
            bool awake = false;   // what takes the load: this track ran its strip, inserts and graph pass
            size_t begin = 0;
            int next = m_liveMixerHead[track];
            const float* input = inputs[track];
            if(!input) return false;
            // A Layers track hands over a pair: at the internal rate the engine's own right channel, at another project rate the converted copy the caller passes (inputsRight).
            const float* inputR = inputsRight ? inputsRight[track] : nullptr;
            if(!inputR && m_trackStereoIn.test(track) && input == m_trackSignal[track].data()) inputR = m_trackSignalR[track].data();
            auto& dip = m_chainDip[track];
            const uint32_t dipN = chainDipFrames();
            while(true)
            {
                size_t end = next >= 0 ? m_liveMixer[next].frame : liveBlock;
                bool split = false;   // the bottom of the dip is a segment boundary: the queued node edits land between two samples
                if(dip.phase == 1 && begin + (dipN - dip.position) < end) { end = begin + (dipN - dip.position); split = true; }
                if(end > begin)
                {
                    // The track handover (normal levels, 2026-11-01): the word-scale track output goes up wordToMix (x4, exact) to the mix level, with the inversion.
                    const float sign = m_liveInverted[track] ? -mix::wordToMix : mix::wordToMix;
                    float loudest = 0.0f;
                    const bool layerPair = inputR != nullptr;   // a Layers track hands over a pair, at every project rate
                    if(dip.phase == 0)
                        for(size_t f = begin; f < end; ++f)
                        {
                            signal[f] = input[f] * sign;
                            loudest = std::max(loudest, std::fabs(signal[f]));
                            if(layerPair) { signalR[f] = inputR[f] * sign; loudest = std::max(loudest, std::fabs(signalR[f])); }
                        }
                    else   // the 10 ms dip of a node edit (modular chain C1): 5 ms down to 0, the edits, 5 ms up
                        for(size_t f = begin; f < end; ++f)
                        {
                            const float g = dip.phase == 0 ? 1.0f : dip.phase == 3 ? 0.0f : dip.phase == 1 ? 1.0f - float(dip.position) / float(dipN) : float(dip.position) / float(dipN);   // phase 3 = held at 0 until the next block makes the new stage order (C5)
                            signal[f] = input[f] * sign * g;
                            loudest = std::max(loudest, std::fabs(signal[f]));
                            if(layerPair) signalR[f] = inputR[f] * sign * g;
                            if(dip.phase != 0 && dip.phase != 3 && ++dip.position >= dipN) { if(dip.phase == 2) dip = ChainDip{}; else break; }
                        }
                    if(loudest > 0.0f || m_mixGraph.trackTail(track))   // an asleep segment costs nothing but its ramp (an encoder or an insert tail keeps it awake)
                    {
                        awake = true;
                        m_mixGraph.setTrackKey(track, signal.data() + begin, end - begin, begin);   // CAP5: the audio key of a Duck insert (the track's output before its nodes)
                        const bool stereo = layerPair || m_mixGraph.trackInsertsStereo(track);   // a stereo kind in the chain, or a Layers track: chain, strip and pan run on a pair (RC 2026-11-02)
                        if(stereo && !layerPair) std::copy(signal.begin() + begin, signal.begin() + end, signalR.begin() + begin);
                        m_mixGraph.processTrackInserts(track, signal.data() + begin, end - begin, begin, stereo ? signalR.data() + begin : nullptr, m_tracks[track].layers.layered() ? SIZE_MAX : m_tracks[track].nodesBefore[3]);   // modular chain C1: the free nodes run right after the voice chain, before the strip; no-op with no slot filled (11b: the nodes placed among the stages ran in the chain)
                        if(stereo && !m_stripStereo.test(track)) m_stripsR[track] = m_strips[track];   // turning stereo: the right strip goes on from where the one strip was
                        m_stripStereo.assign(track, stereo);
                        m_strips[track].process(signal.data() + begin, uint32_t(end - begin));   // exact no-op while the strip is flat
                        if(stereo) m_stripsR[track].process(signalR.data() + begin, uint32_t(end - begin));
                        dropApply(track, signal.data(), stereo ? signalR.data() : nullptr, begin, end);
                        const auto level = m_mixGraph.mix(track, signal.data(), begin, end, m_mixGraph.routed(track, graphOut), side, stereo ? signalR.data() : nullptr);
                        peak = std::max(peak, level.peak);
                        squares += level.sumSquares;
                    }
                    else
                    {
                        m_mixGraph.skip(track, end - begin);
                        m_mixGraph.clearTrackKey(track, end - begin, begin);
                        if(!m_strips[track].flat()) { m_strips[track].reset(); m_stripsR[track].reset(); }   // an asleep track keeps no filter or comp memory
                        m_mixGraph.sleepTrackInserts(track);
                    }
                }
                if(dip.phase == 1 && dip.position >= dipN) { applyChainEdits(track); dip.phase = m_pendingTrack.test(track) || m_layerLayoutPending[track] != 0 || m_analysisMdTrackBlock[track].order() != m_tracks[track].stageOrder ? 3 : 2; dip.position = 0; }   // a waiting machine (Roll declick) lands at the next block start
                if(!split)
                {
                    if(next < 0) break;
                    applyLiveMixerUpdate(m_liveMixer[next]);
                    next = m_liveMixerNext[next];
                }
                begin = end;
            }
            if(printed) { if(tapped) printAppend(m_tapOut[track][0].data(), m_tapOut[track][1].data()); else printAppend(m_printTrack[0].data(), m_printTrack[1].data()); }
            m_trackPlayed.set(track, awake);
            m_meterPeak[track] = peak;
            m_meterSq[track] = squares;
            if(listening)
            {
                if(tapped) m_listen.block(track, m_tapOut[track][0].data(), m_tapOut[track][1].data(), liveBlock);
                else if(printed) m_listen.block(track, m_printTrack[0].data(), m_printTrack[1].data(), liveBlock);
                else m_listen.block(track, m_listenTap[0].data(), m_listenTap[1].data(), liveBlock);
            }
            // a track that slept is not stamped on its own (128 clock reads a block were a cost of their own): its time joins the next awake track's or the part below
            if(awake) spent.toTrack(cost::trackMix, track, 4);
            else if(spent.live() && spent.meter()->units()) spent.to(cost::trackMix, 1);
        }
        spent.to(cost::trackMix, 0);
        if(listening) m_listen.endBlock(liveBlock, m_trackCount);
        FNA_LAP(lap, evTrackMix);
        m_mixGraph.renderBuses(graphOut);
        if(m_print.armed && m_print.kind != 0) printAppend(m_mixGraph.printBlock(), m_mixGraph.printBlock() + MixGraph::blockFrames);
        m_mixGraph.settleRoutes(smoothingFrames());
        FNA_LAP_SKIP(lap);
        // Keep the completed main bus for the next block's recorder input, before returns and master processing.
        // The recorder records on the word scale (its MLEV and the words it writes are the hardware's): the main bus back down by mixToWord.
        // The original's mix window is 6 dB above the words of the tracks: factory patterns that resample the mix (51 to 64) have the ROM's level with it (2026-12-29).
        constexpr float recorderWindow = 2.0f * mix::mixToWord;
        for(size_t f = 0; f < liveBlock; ++f) captureMasterTail(outputs[MixerCandidate::MainLeft][f] * recorderWindow, outputs[MixerCandidate::MainRight][f] * recorderWindow);
        FNA_LAP_SKIP(lap);
        fxFinishBlock(outputs);
        FNA_LAP(lap, evAux);
        m_liveMixerCount = 0;
        return true;
    }


    // ---- FNA extension effects (docs/MIXER.md (Extra effects for 1.0)) -----------------------------------------------------------

    void Engine::setAuxParams(const fx::AuxParams& params)
    {
        m_auxParams = params;
        m_auxParams.engine = std::min<uint8_t>(params.engine, uint8_t(fx::auxEngineCount - 1));
        for(auto& value : m_auxParams.p) value = fx::knob(value);
        m_aux.setParams(m_auxParams);
    }

    void Engine::syncFxRuntime(FxRuntime& runtime, const size_t track, const fx::TrackFx& source)
    {
        if(runtime.mask == m_fxMask && source == runtime.source) return;
        runtime.mask = m_fxMask;
        runtime.source = source;
        runtime.fx = fx::gated(source, m_fxMask);
        runtime.punchOn = runtime.fx.punchOn();
        runtime.auxAmt = runtime.fx.auxOn() ? (runtime.fx.auxSend / 128.0f) * (runtime.fx.auxSend / 128.0f) : 0.0f;
        runtime.active = runtime.punchOn;
        if(runtime.punchOn) runtime.punch = fx::PunchPlan::from(runtime.fx, m_sampleRate); else m_fxPunch[track].reset();
    }

    void Engine::fxBeginBlock()
    {
        m_fxEditCount = 0;
        m_fxTrigBits.fill(TrackMask{});
        m_fxOffBits.fill(TrackMask{});
        m_fxAuxSends = false;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            const auto& source = m_runtimeTracks[track].fx;
            syncFxRuntime(m_fxLive[track], track, source);
            syncFxRuntime(m_fxPost[track], track, source);
            m_fxShadow[track] = source;
        }
        for(auto& channel : m_auxIn) channel.fill(0.0f);
    }

    // An event changed the track's fx parameters at `frame`: the block route replays the change at that frame in its post-chain pass.
    void Engine::fxNoteEdit(const size_t track, const size_t frame)
    {
        if(track >= m_trackCount) return;
        const auto& source = m_runtimeTracks[track].fx;
        if(source == m_fxShadow[track]) return;
        m_fxShadow[track] = source;
        syncFxRuntime(m_fxLive[track], track, source);
        if(m_fxEditCount < m_fxEdits.size()) m_fxEdits[m_fxEditCount++] = {uint8_t(frame), uint8_t(track), source};
    }

    // Block-routed track: Punch over the 32 frames of the recovered chain output, in place, then the AUX amount
    // per frame for the mixer pass.
    void Engine::fxProcessTrack(const size_t track)
    {
        auto& runtime = m_fxPost[track];
        std::array<uint8_t, 16> mine{};
        size_t mineCount = 0;
        for(size_t i = 0; i < m_fxEditCount && mineCount < mine.size(); ++i)
            if(m_fxEdits[i].track == track) mine[mineCount++] = uint8_t(i);
        m_fxAuxTrack[track] = false;
        if(!runtime.active && runtime.auxAmt <= 0 && mineCount == 0) return;
        auto& out = m_liveOut[track][0];
        size_t next = 0;
        // Punch sleeps (state cleared, output exactly zero) while it is at rest and the block is silent.
        bool punchSleeps = runtime.punchOn && mineCount == 0 && m_fxPunch[track].resting();
        if(punchSleeps) for(size_t f = 0; f < liveBlock && punchSleeps; ++f) punchSleeps = out[f] == 0.0f;
        if(punchSleeps) m_fxPunch[track].reset();
        for(size_t f = 0; f < liveBlock; ++f)
        {
            while(next < mineCount && m_fxEdits[mine[next]].frame <= f) syncFxRuntime(runtime, track, m_fxEdits[mine[next++]].fx);
            // A non-finite voice sample must not enter a node with memory (it would stay in the followers and the AUX feedback).
            out[f] = finiteClamp(out[f], -1.0e6f, 1.0e6f, m_nonFinite[track]);
            if(runtime.punchOn && !punchSleeps)
                out[f] = clamp(m_fxPunch[track].process(runtime.punch, out[f]), -mixGuard, mixGuard);
            m_fxAuxAmt[track][f] = runtime.auxAmt;
            if(runtime.auxAmt > 0) m_fxAuxTrack[track] = true;
        }
        // Per block: a state that is not finite resets its node; subnormal state is flushed (review M2, M7).
        if(runtime.punchOn && !m_fxPunch[track].settle()) { m_fxPunch[track].reset(); m_nonFinite[track].add(); }
        if(m_fxAuxTrack[track]) m_fxAuxSends = true;
    }

    // After the mixer pass: the AUX bus processes its sends and its return joins the main bus (before master EQ).
    void Engine::fxFinishBlock(const std::array<float*, MixerCandidate::BusCount>& outputs)
    {
        if(!(m_fxMask & fx::FeatureAux)) return;
        bool input = false;
        // The AUX bus runs on the word scale (a word-scale wrap: the sends come in at the mix level, x mixToWord in, x wordToMix out).
        if(m_fxAuxSends)
            for(size_t f = 0; f < liveBlock; ++f)
            {
                m_auxIn[0][f] *= mix::mixToWord; m_auxIn[1][f] *= mix::mixToWord;
                input = input || std::fabs(m_auxIn[0][f]) > 1e-9f || std::fabs(m_auxIn[1][f]) > 1e-9f;
            }
        if(!input && !m_aux.active()) return;
        const bool ran = m_aux.process(m_auxIn[0].data(), m_auxIn[1].data(), m_auxOut[0].data(), m_auxOut[1].data(), input, m_sampleRate);
        if(const auto faults = m_aux.takeFaults()) m_nonFiniteMix.add(faults);
        if(!ran) return;
        for(size_t f = 0; f < liveBlock; ++f)
        {
            outputs[MixerCandidate::MainLeft][f] += m_auxOut[0][f] * mix::wordToMix;
            outputs[MixerCandidate::MainRight][f] += m_auxOut[1][f] * mix::wordToMix;
        }
    }

}
