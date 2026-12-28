// Engine, the per-machine knob setters (positional knobs -> machine controls); refactor 4 folds these into the machine table (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    bool Engine::setTrxBdKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxBdCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxBdCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxBd)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxSdKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxSdCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxSdCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxSd, trxSdTables().clipCurve)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxXtKnobs(size_t track, const std::array<double,7>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxXtCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxXtCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxXt)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxXcKnobs(size_t track, const std::array<double,7>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxXcCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxXtCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxXc, TrxXtCandidate::Variant::Xc)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxRsKnobs(size_t track, const std::array<double,3>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxRsCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxRsCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxRs)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxB2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxB2Candidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxB2Candidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxB2, trxB2Tables().hold)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setEfmKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isEfmMachine(m_tracks[track].machine)) return false;
        const auto kind = efmKindOf(m_tracks[track].machine);
        auto parameters = m_tracks[track];
        if(!EfmLaws::fromKnobs(kind, recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.efm[size_t(kind)])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxChKnobs(size_t track, const std::array<double,5>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxChCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxHatCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxCh, TrxHatCandidate::Variant::Closed)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxOhKnobs(size_t track, const std::array<double,5>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxOhCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxHatCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxOh, TrxHatCandidate::Variant::Open)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxCpKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxCpCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxCpCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxCp)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxCbKnobs(size_t track, const std::array<double,6>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxCbCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxCbCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxCb, m_trxCbFna.view(m_tableSource).decay)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setPiBdKnobs(size_t track, const std::array<double,6>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdPiBdCandidate) return false;
        auto parameters = m_tracks[track];
        if(!PiBdCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.piBd, piControlTable())) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setPiKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isLaterPiMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        const bool ok = withPiRaw(parameters.machine, parameters, [&](auto tag, auto& raw) {
            using M = typename decltype(tag)::type;
            std::array<double, M::parameterCount> own{};
            for(size_t i = 0; i < own.size(); ++i) own[i] = knobs[i];
            recordMachineKnobs(parameters, knobs);
            return M::fromKnobs(own, raw, piTablesFor<M>());
        });
        return ok && setTrackParameters(track, parameters);
    }

    bool Engine::setPiMaKnobs(size_t track, const std::array<double,5>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdPiMaCandidate) return false;
        auto parameters = m_tracks[track];
        if(!PiMaCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), piMaTables(), parameters.mdGndFamily.piMa)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxCyKnobs(size_t track, const std::array<double,6>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxCyCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxCyCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxCy)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxMaKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxMaCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxMaCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxMa)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setInpKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isInpMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        const auto kind = inpKindOf(parameters.machine);
        if(!InpCandidate::fromKnobs(kind, recordMachineKnobs(parameters, knobs), inpTables(), parameters.mdGndFamily.inp[size_t(kind)])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxClKnobs(size_t track, const std::array<double,6>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxClCandidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxClCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxCl)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setWaveKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdWaveCandidate) return false;
        auto parameters = m_tracks[track];
        if(!WaveCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.wave)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setGranularKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isGranularMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        if(!GranularCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.granular)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMultiKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdMultiCandidate) return false;
        auto parameters = m_tracks[track];
        if(!MultiCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.multi)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMiVaKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdMiVaCandidate) return false;
        auto parameters = m_tracks[track];
        if(!MiVaCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.miVa)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMiPercKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isMiPercMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        if(!MiNoisCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.miPerc[miPercKindOf(parameters.machine)])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setPhysKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isMiPhysMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        if(!miphys::PhysSource::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.phys)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMiSynthKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isMiSynthMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        if(!MiVcfCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.miSynth[miSynthSlot(parameters.machine)])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setCircuitKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdCircuitCandidate) return false;
        auto parameters = m_tracks[track];
        if(!CircuitCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.circuit)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setFaustKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isFaustMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        const size_t slot = faustSlotOf(parameters.machine);
        if(!faustlaw::fromKnobs(slot, recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.faust[slot])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setVa2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdVa2Candidate) return false;
        auto parameters = m_tracks[track];
        if(!Va2Candidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.va2)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setChaosKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdChaosCandidate) return false;
        auto parameters = m_tracks[track];
        if(!ChaosCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.chaos)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setPartialsKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdPartialsCandidate) return false;
        auto parameters = m_tracks[track];
        if(!PartialsCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.partials)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !isMmMachine(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        if(!MmMachineCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.mm)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmPage(size_t track, size_t group, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || !hasMmChain(m_tracks[track].machine) || group >= 3) return false;
        auto parameters = m_tracks[track];
        auto next = parameters.mdGndFamily.mm;
        for(size_t i = 0; i < knobs.size(); ++i)
        {
            if(!MmMachineCandidate::validKnob(knobs[i])) return false;
            next.page[group * 8 + i] = uint8_t(knobs[i]);
        }
        parameters.mdGndFamily.mm = next;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmJoystick(size_t track, const std::array<uint8_t, 4>& position)
    {
        if(!settledTrack(track) || !hasMmChain(m_tracks[track].machine)) return false;
        for(const auto v : position) if(v > 127) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mm.joystick = position;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmPortMode(size_t track, int mode)
    {
        if(!settledTrack(track) || !hasMmChain(m_tracks[track].machine) || mode < 0 || mode > 1) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mm.portMode = uint8_t(mode);
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmRouting(size_t track, int outputs, int input)
    {
        if(!settledTrack(track) || !isMmMachine(m_tracks[track].machine) || outputs < 0 || outputs > 7 || input < 0 || input > int(MmMachineCandidate::noInput)) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mm.outputs = uint8_t(outputs);
        parameters.mdGndFamily.mm.input = uint8_t(input);
        return setTrackParameters(track, parameters);
    }

    // The processor of three a Monomachine track sits on: the tracks before it on the same processor are what an FX machine on it can hear (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))).
    // A track an insert FX replaces on every bus it adds to (or that adds to none) does not reach the mix.
    bool Engine::mmConsumed(const size_t track) const
    {
        if(track >= m_trackCount || !isMmMachine(m_runtimeTracks[track].machine)) return false;
        const auto& mine = m_runtimeTracks[track].mdGndFamily.mm;
        if(mine.outputs == 0) return true;   // a track that is sent nowhere is silent, as in the Editor
        const size_t groupBase = track / trackGroupSize * trackGroupSize, processor = track % trackGroupSize / 3;
        for(size_t b = 0; b < 3; ++b)
        {
            if(((mine.outputs >> b) & 1) == 0) continue;
            // the serial link: the first processor of a pair reaches the output through bus AB of the second (an insert there replaces it as well)
            const size_t reach = b == 0 && processor % 2 == 0 ? 5 : 2;
            const size_t last = std::min(groupBase + processor * 3 + reach, groupBase + trackGroupSize - 1);
            bool replaced = false;
            for(size_t later = track + 1; later <= last && later < m_trackCount && !replaced; ++later)
            {
                const auto& other = m_runtimeTracks[later];
                if(!isMmMachine(other.machine) || !MmMachineCandidate::isFx(mmKindOf(other.machine))) continue;
                replaced = other.mdGndFamily.mm.input == 4 + b && ((other.mdGndFamily.mm.outputs >> b) & 1) != 0;   // an insert on the bus (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)))
            }
            if(!replaced) return false;   // this bus reaches the output
        }
        return true;
    }

    // One frame of a Monomachine track's stereo output into the history the FX machines read their bus from.
    void Engine::mmPushStereo(const size_t track)
    {
        if(track >= m_trackCount) return;
        const size_t i = track;
        mmBusGateStep(i);
        const auto& sum = m_mmStereoSum[i];
        const uint32_t frame = uint32_t(m_frame);
        if(sum[0] == 0.0f && sum[1] == 0.0f)
        {
            // A zero sum writes a zero word whatever the gate. A track that is not a Monomachine (its sum is never added to) writes nothing more once mmHistory
            // consecutive frames of zeros stand in its history: the words are the zeros already there. The run restarts after any gap (a block the track
            // did not render) because the history is indexed by frame.
            const uint8_t run = frame == m_mmHistLastFrame[i] + 1 ? m_mmHistZeroRun[i] : uint8_t(0);
            m_mmHistLastFrame[i] = frame;
            if(run >= mmHistory) return;
            m_mmHistZeroRun[i] = uint8_t(run + 1);
            m_mmHistLeft[i][frame & (mmHistory - 1)] = 0;
            m_mmHistRight[i][frame & (mmHistory - 1)] = 0;
            return;
        }
        m_mmHistZeroRun[i] = 0;
        m_mmHistLastFrame[i] = frame;
        const float gate = m_mmBusGate[i];
        const auto word = [](const float x) { return int32_t(std::clamp(std::lround(double(x) * 8388608.0), -8388608L, 8388607L)); };   // a 24-bit word (NaN does not occur)
        m_mmHistLeft[i][frame & (mmHistory - 1)] = word(sum[0] * gate);
        m_mmHistRight[i][frame & (mmHistory - 1)] = word(sum[1] * gate);
    }

    // The input of an FX machine for the 32 frames before the current one: the tracks before it on its processor are replayed through the dispatcher's bus stages
    // (MmBus, exact against the original) from their histories, then the machine's own routing word picks the bus, the tap or the audio input.
    void Engine::mmFxInput(SourceVoice& voice, const size_t track)
    {
        const size_t position = track % trackGroupSize % 3, first = track - position;
        const size_t processor = track % trackGroupSize / 3;
        const auto& mine = m_runtimeTracks[track].mdGndFamily.mm;
        std::array<int32_t, 64> bus{}, rx{};
        const uint64_t start = m_frame >= 32 ? m_frame - 32 : 0;
        // The tracks of one processor, `count` of them from `firstTrack`, replayed through the dispatcher's bus stages (MmBus) over the 16 frames from `from`.
        const auto replay = [&](mm::MmBus& mmBus, const size_t firstTrack, const size_t count, const uint64_t from, const mm::MmBus::Block& audio)
        {
            for(size_t q = 0; q < count; ++q)
            {
                const size_t other = firstTrack + q;
                const auto& o = m_runtimeTracks[other].mdGndFamily.mm;
                const bool fx = isMmMachine(m_runtimeTracks[other].machine) && MmMachineCandidate::isFx(mmKindOf(m_runtimeTracks[other].machine));
                const uint32_t routing = MmMachineCandidate::routingWord(o.outputs, o.input, fx);
                mmBus.loadAudioInput(routing, audio);
                mm::MmBus::Block out{};
                for(size_t f = 0; f < 16; ++f)
                {
                    const uint64_t frame = (from + f) & (mmHistory - 1);
                    out[2 * f] = m_mmHistLeft[other][frame];
                    out[2 * f + 1] = m_mmHistRight[other][frame];
                }
                std::array<int32_t, mm::MmBus::monoWords> mono{};
                for(size_t f = 0; f < 16; ++f) mono[f] = (out[2 * f] + out[2 * f + 1]) / 2;
                mmBus.write(routing, out, mono, q);
            }
        };
        for(size_t half = 0; half < 2; ++half)
        {
            mm::MmBus::Block audio{};
            for(size_t f = 0; f < 16; ++f)
            {
                const uint64_t frame = start + half * 16 + f;
                audio[2 * f] = m_inputWordsLeft[frame & (m_inputWordsLeft.size() - 1)];
                audio[2 * f + 1] = m_inputWordsRight[frame & (m_inputWordsRight.size() - 1)];
            }
            mm::MmBus mmBus;
            if(processor % 2 == 1)
            {
                // DSP1's buses and tap start with the final buses and tap of the processor before it, one block (16 frames) older (the serial link, docs/MACHINES.md (Monomachine FX machines and the bus model (review record)))
                mm::MmBus producer;
                replay(producer, first - 3, 3, start + half * 16 - 16, audio);
                mmBus.receiveLink(producer);
            }
            else
            {
                // DSP2's tap is one of two alternating buffers: its first track reads what the last track of the processor wrote two blocks (32 frames) ago
                mm::MmBus::Block stale{};
                const size_t lastTrack = std::min(first + 2, m_trackCount - 1);
                for(size_t f = 0; f < 16; ++f)
                {
                    const uint64_t frame = (start + half * 16 + f - 32) & (mmHistory - 1);
                    stale[2 * f] = m_mmHistLeft[lastTrack][frame];
                    stale[2 * f + 1] = m_mmHistRight[lastTrack][frame];
                }
                mmBus.setTap(stale);
            }
            replay(mmBus, first, position, start + half * 16, audio);
            const uint32_t routing = MmMachineCandidate::routingWord(mine.outputs, mine.input, true);
            mmBus.loadAudioInput(routing, audio);
            if(mine.input != MmMachineCandidate::noInput)
            {
                const auto input = mmBus.input(routing, 0);
                for(size_t i = 0; i < 32; ++i) bus[half * 32 + i] = (*input.block)[i];
            }
            for(size_t i = 0; i < 32; ++i) rx[half * 32 + i] = audio[i];
        }
        voice.mdMm().setFxInput(bus.data(), rx.data());
    }

    bool Engine::setMmMulti(size_t track, const std::array<double,4>& knobs)
    {
        if(!settledTrack(track) || !hasMmChain(m_tracks[track].machine)) return false;
        auto parameters = m_tracks[track];
        for(size_t i = 0; i < knobs.size(); ++i)
        {
            if(!MmMachineCandidate::validKnob(knobs[i])) return false;
            parameters.mdGndFamily.mm.multi[i] = uint8_t(knobs[i]);
        }
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMmLfo(size_t track, size_t lfo, const std::array<double,8>& values)
    {
        if(!settledTrack(track) || !hasMmChain(m_tracks[track].machine) || lfo >= 3) return false;
        for(const double v : values) if(!MmMachineCandidate::validKnob(v)) return false;
        mmlfo::Params p;
        p.page = uint8_t(values[0]); p.dest = uint8_t(values[1]); p.trig = uint8_t(values[2]); p.wave = uint8_t(values[3]);
        p.mult = uint8_t(values[4]); p.speed = uint8_t(values[5]); p.interlace = uint8_t(values[6]); p.depth = uint8_t(values[7]);
        if(!MmMachineCandidate::validLfo(p)) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mm.lfo[lfo] = p;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setTrxS2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdTrxS2Candidate) return false;
        auto parameters = m_tracks[track];
        if(!TrxS2Candidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.trxS2)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setE12BdKnobs(size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdE12BdCandidate) return false;
        auto parameters = m_tracks[track];
        if(!E12BdCandidate::fromKnobs(recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.e12Bd)) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setE12SingleKnobs(size_t track, const E12Kind kind, const std::array<double,8>& knobs)
    {
        MachineType machine{};
        if(!settledTrack(track) || !isE12SingleKind(kind) || !e12MachineOfKind(kind, machine) || m_tracks[track].machine != machine) return false;
        auto parameters = m_tracks[track];
        if(!E12SingleCandidate::fromKnobs(kind, recordMachineKnobs(parameters, knobs), parameters.mdGndFamily.e12Single[e12SingleSlot(kind)])) return false;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setE12PairKnobs(size_t track, const E12Kind kind, const std::array<double,8>& knobs)
    {
        MachineType machine{};
        if(!settledTrack(track) || !isE12PairKind(kind) || !e12MachineOfKind(kind, machine) || m_tracks[track].machine != machine) return false;
        auto parameters = m_tracks[track];
        if(!E12PairCandidate::fromKnobs(kind, recordMachineKnobs(parameters, knobs), e12Tables(), parameters.mdGndFamily.e12Pair[e12PairSlot(kind)])) return false;
        return setTrackParameters(track, parameters);
    }

    // The E12 retrigger interval (RTIM) is divided by the tempo word: recompute the records of every E12 track from their knob words when the tempo changes.
    void Engine::refreshE12TempoControls()
    {
        if(!m_liveMode) return;   // the analysis route keeps the recorded boot tempo (125 BPM = 3000)
        const int32_t scalar = int32_t(m_liveTempoScalar);
        if(e12writer::tempoScalar() == scalar) return;
        e12writer::setTempoScalar(scalar);
        const auto refresh = [&](TrackParameters& t)
        {
            E12BdCandidate::fromKnobWords(t.mdGndFamily.e12Bd.words, t.mdGndFamily.e12Bd);
            for(size_t slot = 0; slot < e12SingleSlotCount; ++slot)
                E12SingleCandidate::fromKnobWords(e12SingleKinds[slot], t.mdGndFamily.e12Single[slot].words, t.mdGndFamily.e12Single[slot]);
            for(size_t slot = 0; slot < e12PairSlotCount; ++slot)
                E12PairCandidate::fromKnobWords(e12PairKinds[slot], t.mdGndFamily.e12Pair[slot].words, e12Tables(), t.mdGndFamily.e12Pair[slot]);
        };
        for(auto& t : m_tracks) refresh(t);
        for(auto& t : m_runtimeTracks) refresh(t);
        for(auto& t : m_smoothedTracks) refresh(t);
        for(auto& t : m_transitionTargets) refresh(t);
    }

    void Engine::refreshE12PairControls()
    {
        for(auto& track : m_tracks)
            for(size_t slot = 0; slot < e12PairSlotCount; ++slot)
            {
                auto& controls = track.mdGndFamily.e12Pair[slot];
                E12PairCandidate::fromKnobWords(e12PairKinds[slot], controls.words, e12Tables(), controls);
            }
    }

    bool Engine::setGndRawKnobs(size_t track, const std::array<double,4>& knobs)
    {
        if(!settledTrack(track) || !isGndFamilyMachine(m_tracks[track].machine)) return false;
        if(isGndPlainMachine(m_tracks[track].machine))
        {
            // Positional knobs: NS reads the first (DEC), IM all four, EMPTY none.
            auto parameters = m_tracks[track];
            if(parameters.machine == MachineType::MdGndNsCandidate)
            {
                if(!GndNsRawSourceCandidate::fromKnob(knobs[0], parameters.mdGndFamily.ns)) return false;
                recordMachineKnobs(parameters, knobs);
            }
            else if(parameters.machine == MachineType::MdGndImCandidate)
            {
                if(!GndImRawSourceCandidate::fromKnobs(knobs, parameters.mdGndFamily.im)) return false;
                recordMachineKnobs(parameters, knobs);
            }
            else if(parameters.machine == MachineType::MdTrxBdCandidate || parameters.machine == MachineType::MdTrxSdCandidate ||
                    parameters.machine == MachineType::MdTrxXtCandidate || parameters.machine == MachineType::MdTrxXcCandidate ||
                    parameters.machine == MachineType::MdTrxRsCandidate || parameters.machine == MachineType::MdTrxB2Candidate ||
                    parameters.machine == MachineType::MdTrxChCandidate ||
                    parameters.machine == MachineType::MdTrxOhCandidate ||
                    parameters.machine == MachineType::MdTrxCpCandidate ||
                    parameters.machine == MachineType::MdTrxCbCandidate ||
                    parameters.machine == MachineType::MdTrxCyCandidate ||
                    parameters.machine == MachineType::MdTrxMaCandidate ||
                    parameters.machine == MachineType::MdTrxClCandidate || parameters.machine == MachineType::MdMiVaCandidate || isMiSynthMachine(parameters.machine) || isMiPhysMachine(parameters.machine) || isFaustMachine(parameters.machine) || parameters.machine == MachineType::MdCircuitCandidate || parameters.machine == MachineType::MdVa2Candidate || parameters.machine == MachineType::MdPartialsCandidate || parameters.machine == MachineType::MdChaosCandidate || parameters.machine == MachineType::MdMultiCandidate || parameters.machine == MachineType::MdWaveCandidate || isGranularMachine(parameters.machine) || isMmMachine(parameters.machine) ||
                    parameters.machine == MachineType::MdTrxS2Candidate ||
                    isMiPercMachine(parameters.machine) || isEfmMachine(parameters.machine) || isPiMachine(parameters.machine) || isInpMachine(parameters.machine) || isE12Machine(parameters.machine) || isMdSampleMachine(parameters.machine))
                return false;   // three to eight knobs: setE12BdKnobs / setTrxS2Knobs / setTrxBdKnobs / setTrxSdKnobs / setTrxXtKnobs / setTrxXcKnobs / setTrxRsKnobs / setTrxB2Knobs / setEfmKnobs / setPiMaKnobs / setTrxChKnobs / setTrxOhKnobs / setTrxCpKnobs / setTrxCbKnobs / setTrxCyKnobs / setTrxMaKnobs / setTrxClKnobs / setPiBdKnobs / setInpKnobs
            return setTrackParameters(track, parameters);
        }
        GndControlCandidate::Mapping mapped;
        if(!GndControlCandidate::fromKnobs(knobs, mapped)) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndSinCandidate.rawSource = true;
        parameters.mdGndSinCandidate.rawControls = mapped.raw;
        parameters.mdGndSinCandidate.rawKnobsValid = true;
        for(size_t i = 0; i < 4; ++i) parameters.mdGndSinCandidate.rawKnobs[i] = uint8_t(knobs[i]);
        return setTrackParameters(track, parameters);
    }


}
