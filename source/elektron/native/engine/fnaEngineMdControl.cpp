// The Machinedrum MID and CTR machines inside the engine (docs/DSP-MD.md (MID and CTR machines (review record))): the glue between the pure models (fnaMdMidi.h, fnaMdCtrl.h),
// the sequencer's events and the engine's kit words.
#include "fnaEngine.h"

#include <algorithm>
#include <cmath>

namespace fna
{
    namespace
    {
        constexpr uint64_t lfoSampleDelay = 13;
        // The lock parameter that writes kit word p of a track's own parameters, or -1.
        int kitLockOf(const unsigned p)
        {
            if(p < 4) return int(LockParameter::MdGndPitch) + int(p);
            if(p < 8) return int(LockParameter::MdMachineSlot4) + int(p) - 4;
            switch(p)
            {
            case 8: return int(LockParameter::MdAmplitudeModDepth);
            case 9: return int(LockParameter::MdAmplitudeModRate);
            case 10: return int(LockParameter::EqFrequency);
            case 11: return int(LockParameter::EqGain);
            case 12: return int(LockParameter::MdFilterFrequency);
            case 13: return int(LockParameter::MdFilterWidth);
            case 14: return int(LockParameter::MdFilterResonance);
            case 15: return int(LockParameter::MdRateReduction);
            case 16: return int(LockParameter::MdDrive);
            case 17: return int(LockParameter::MdVolume);
            case 18: return int(LockParameter::MdPan);
            case 19: return int(LockParameter::MdDelaySend);
            case 20: return int(LockParameter::MdReverbSend);
            case 21: return int(LockParameter::MdLfoSpeed);
            case 22: return int(LockParameter::MdLfoDepth);
            case 23: return int(LockParameter::MdLfoMix);
            default: return -1;
            }
        }
        unsigned knob(const float v) { return unsigned(std::clamp(int(std::lround(v)), 0, 127)); }
    }

    // What the CTR machines write through: the other tracks' kit words and the master effect knobs.
    struct Engine::CtrSink
    {
        Engine& e;
        uint64_t frame;
        [[nodiscard]] unsigned read(const unsigned t, const unsigned p) const { return e.kitWord(t, p); }
        [[nodiscard]] bool eligible(const unsigned t, const unsigned p) const
        {
            if(t >= e.m_trackCount || e.m_controlRole[t] != ControlRole::None) return false;
            return !(e.m_tracks[t].machine == MachineType::MdRamRecorderCandidate && p < 8);
        }
        void write(const unsigned t, const unsigned p, const unsigned v) { if(t < e.m_trackCount) e.writeKitWord(t, p, v); }
        void writeFx(const unsigned fx, const unsigned p, const unsigned v)
        {
            if(e.m_fxWriteCount < maximumFxWrites) e.m_fxWrites[e.m_fxWriteCount++] = {frame, uint8_t(fx), uint8_t(p), uint8_t(v)};
        }
    };

    unsigned Engine::kitWord(const size_t track, const unsigned p) const
    {
        if(track >= m_trackCount || p >= 24) return 0;
        switch(m_controlRole[track])
        {
        case ControlRole::None: break;
        case ControlRole::Midi: return m_midi[track].param(p);
        default: return m_ctrl[track].param(p);
        }
        const auto& t = m_tracks[track];
        switch(p)
        {
        case 8: return knob(t.mdTrack.amplitudeModDepth);
        case 9: return knob(t.mdTrack.amplitudeModRate);
        case 10: return knob(t.eqFrequency);
        case 11: return knob(t.eqGain);
        case 12: return knob(t.mdTrack.filterFrequency);
        case 13: return knob(t.mdTrack.filterWidth);
        case 14: return knob(t.mdTrack.filterResonance);
        case 15: return knob(t.mdTrack.rateReduction);
        case 16: return knob(t.mdTrack.drive);
        case 17: return knob(t.mdMixer.volume);
        case 18: return knob(t.mdMixer.pan);
        case 19: return knob(t.mdMixer.delaySend);
        case 20: return knob(t.mdMixer.reverbSend);
        case 21: return knob(t.mdLfo.speed);
        case 22: return knob(t.mdLfo.depth);
        case 23: return knob(t.mdLfo.mix);
        default: break;
        }
        if(t.machine == MachineType::MdSamplePlayerCandidate) return t.mdGndFamily.mdSample.knobs[p];
        if(t.machine == MachineType::MdRamRecorderCandidate) return t.mdGndFamily.mdSample.recorderKnobs[p];
        if(t.mdMachineKnobs.valid) return t.mdMachineKnobs.values[p];
        if(t.machine == MachineType::MdGndSinCandidate && p < 4) return t.mdGndSinCandidate.rawKnobs[p];
        return 0;
    }

    // A CTR machine's persistent write of one kit word of a track: what turning the knob does (the track's base parameters change, the runtime
    // parameters follow unless a lock holds the word, the machine's control words and the control clock follow).
    bool Engine::writeKitWord(const size_t track, const unsigned p, const unsigned v)
    {
        if(track >= m_trackCount || p >= 24) return false;
        if(m_controlRole[track] == ControlRole::Midi) { m_midi[track].setParam(p, v); return true; }
        if(m_controlRole[track] != ControlRole::None) { m_ctrl[track].setParam(p, v); return true; }
        const int lock = kitLockOf(p);
        if(lock < 0) return false;
        const auto parameter = LockParameter(lock);
        applyParameterLockTo(m_tracks[track], parameter, float(v));
        const auto mask = m_runtimeLockMasks[track];
        const auto locked = mask.test(size_t(lock));
        if(!locked) applyParameterLockTo(m_runtimeTracks[track], parameter, float(v));
        reapplyLiveMachine(track);
        beginTrackTransition(track);
        return true;
    }

    bool Engine::setControlRole(const size_t track, const ControlRole role, const unsigned midiChannel)
    {
        if(track >= m_trackCount) return false;
        if(m_controlRole[track] == role && (role != ControlRole::Midi || m_midi[track].channel() == (midiChannel & 15u))) return true;
        if(m_controlRole[track] == ControlRole::Midi) m_midi[track].silence(std::max(m_liveEditFrame, m_frame), m_midiOut);
        // keep the 24 words across a role change between control machines; a fresh role starts from the machine's defaults
        std::array<uint8_t, 24> words{};
        const bool wasControl = m_controlRole[track] != ControlRole::None;
        for(unsigned p = 0; p < 24; ++p) words[p] = uint8_t(wasControl ? kitWord(track, p) : 0);
        m_controlRole[track] = role;
        if(role == ControlRole::Midi)
        {
            m_midi[track].reset();
            m_midi[track].setChannel(midiChannel);
            if(wasControl) for(unsigned p = 0; p < 24; ++p) m_midi[track].setParam(p, words[p]);
        }
        else if(role != ControlRole::None)
        {
            const CtrKind kind = role == ControlRole::CtrAll ? CtrKind::All : role == ControlRole::Ctr8p ? CtrKind::EightP :
                role == ControlRole::CtrEcho ? CtrKind::Echo : role == ControlRole::CtrGate ? CtrKind::GateBox :
                role == ControlRole::CtrEq ? CtrKind::Eq : CtrKind::Dynamix;
            m_ctrl[track].setup(kind, unsigned(track));
            if(wasControl) for(unsigned p = 0; p < 24; ++p) m_ctrl[track].setParam(p, words[p]);
        }
        for(unsigned p = 0; p < 24; ++p) pushControlWord(track, p, 0);
        return true;
    }

    void Engine::setControlParam(const size_t track, const unsigned p, const unsigned v)
    {
        if(track >= m_trackCount) return;
        if(m_controlRole[track] == ControlRole::Midi) m_midi[track].setParam(p, v);
        else if(m_controlRole[track] != ControlRole::None) m_ctrl[track].setParam(p, v);
        else return;
        pushControlWord(track, p, 0);
    }

    void Engine::editControlParam(const size_t track, const unsigned p, const unsigned v)
    {
        if(track >= m_trackCount) return;
        const uint64_t frame = std::max(m_liveEditFrame, m_frame);
        if(m_controlRole[track] == ControlRole::Midi) { m_midi[track].edit(frame, p, v, m_midiOut); pushControlWord(track, p, 1); }
        else if(m_controlRole[track] != ControlRole::None)
        {
            CtrSink sink{*this, frame};
            m_ctrl[track].edit(p, v, sink);
            pushControlWord(track, p, 1);
        }
    }

    void Engine::pushControlWord(const size_t track, const unsigned p, const int mode)
    {
        if(!m_liveMode || track >= m_trackCount || p >= 24 || m_controlRole[track] == ControlRole::None) return;
        const unsigned v = m_controlRole[track] == ControlRole::Midi ? m_midi[track].effective(p) : m_ctrl[track].effective(p);
        const uint64_t frame = std::max({m_liveEditFrame, m_frame, m_liveClock.now()});
        if(mode == 0) m_liveClock.forceRawParam(unsigned(track), p, uint16_t(v * MdControlClock::knobScale));
        else if(mode == 1) m_liveClock.setKnobParam(frame, unsigned(track), p, v);
        else m_liveClock.triggerParam(frame, unsigned(track), p, v);
    }

    // One sequencer tick: a MID track counts its note length down, and the LFO's value of every word an armed LFO targets is read (the clock runs
    // to the tick plus 13 frames, the firmware's own sampling delay) and sent when it changed.
    void Engine::controlTick(const uint64_t frame, const bool stepStart)
    {
        flushMidiTrigs();
        uint64_t offCursor = 0;   // notes that end in this tick are switched off track after track, a frame per message
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(m_controlRole[t] != ControlRole::Midi) continue;
            m_midi[t].tick(frame, stepStart, m_midiOut, &offCursor);
            if(!m_liveMode) continue;
            for(unsigned p = 0; p < 24; ++p)
            {
                if(m_liveModMask[t] >> p & 1u)
                {
                    const uint64_t at = frame + lfoSampleDelay;
                    m_liveClock.advanceTo(std::max(at, m_liveClock.now()));
                    m_midi[t].modulate(at, p, int(m_liveClock.effectiveParam(unsigned(t), p) >> 7), m_midiOut);
                }
                else if(m_midi[t].modulated(p)) m_midi[t].modulate(frame, p, -1, m_midiOut);
            }
        }
    }

    // The sequencer's pattern starts (transport start and every pass of the pattern clock, Tick flag 2): every modulator slot hears mod::Trig::PatternStart. The MD control pass
    // takes it on its next 384-frame tick; an MM voice that sounds takes it now, a voice that starts in this first step takes it with its trig (m_patternWindow).
    void Engine::patternStart(const uint64_t /*frame*/)
    {
        m_patternWindow = true;
        if(!m_liveMode) return;
        m_liveClock.patternStart();
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(!isMmMachine(m_runtimeTracks[t].machine)) continue;
            if(m_voices[t].holdsMm()) m_voices[t].mdMm().patternStart();
        }
        for(auto& voice : m_pool)
            if(voice.source.active && voice.source.holdsMm()) voice.source.mdMm().patternStart();
    }

    void Engine::controlEvent(const Event& e)
    {
        const size_t t = e.track;
        const bool midi = m_controlRole[t] == ControlRole::Midi;
        switch(e.type)
        {
        case Event::Type::ResetTrackParameters:
            {
                const uint32_t held = midi ? m_midi[t].lockedMask() : 0u;
                if(midi) m_midi[t].clearLocks(); else m_ctrl[t].clearLocks();
                for(unsigned p = 0; p < 24; ++p) if(held >> p & 1u) pushControlWord(t, p, 2);
            }
            break;
        case Event::Type::SetParameterLock:
            if(isMdControlLockParameter(e.parameter))
            {
                const unsigned v = unsigned(std::clamp(int(std::lround(e.value)), 0, 127));
                if(midi) m_midi[t].lock(mdControlLockIndex(e.parameter), v); else m_ctrl[t].lock(mdControlLockIndex(e.parameter), v);
                pushControlWord(t, mdControlLockIndex(e.parameter), 2);
            }
            break;
        case Event::Type::Trigger:
            if(m_liveMode) m_liveClock.noteTrigger(std::max(e.frame, m_liveClock.now()), unsigned(t));   // the track's LFO is triggered by its trig
            if(midi)
            {
                // the MID tracks that trig in one tick are sent together, in the firmware's passes over the tracks (MdMidiGroup)
                if(m_midiTrigMask && m_midiTrigFrame != e.frame) flushMidiTrigs();
                if(t < 64) { m_midiTrigMask |= uint64_t(1) << t; m_midiTrigFrame = e.frame; }
                else m_midi[t].trigger(e.frame, m_midiOut);
            }
            else { CtrSink sink{*this, e.frame}; m_ctrl[t].trigger(sink); }
            break;
        default: break;
        }
    }

    void Engine::flushMidiTrigs()
    {
        if(!m_midiTrigMask) return;
        const uint64_t mask = m_midiTrigMask;
        m_midiTrigMask = 0;
        MdMidiGroup::trigger(m_midi, mask, m_midiTrigFrame, m_midiOut);
    }

    void Engine::controlStart(const uint64_t frame)
    {
        bool any = false;
        for(size_t t = 0; t < m_trackCount; ++t) any = any || m_controlRole[t] != ControlRole::None;
        if(!any) return;
        // The firmware's first start switches every note off on the 16 channels (frames 2, 4, 5, ... after the start).
        if(!m_midiEverStarted)
        {
            m_midiEverStarted = true;
            for(unsigned c = 0; c < 16; ++c) m_midiOut.push({frame + (c == 0 ? 2u : c + 3u), uint8_t(0xb0 | c), 123, 0, 3});
        }
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(m_controlRole[t] == ControlRole::Midi) m_midi[t].start(frame, m_midiOut);
            else if(m_controlRole[t] != ControlRole::None) m_ctrStartAt[t] = frame + 86;   // the firmware writes the baseline 86 frames after the start
        }
    }

    void Engine::controlStartDue(const uint64_t blockStart)
    {
        for(size_t t = 0; t < m_trackCount; ++t)
        {
            if(!m_ctrStartAt[t] || m_ctrStartAt[t] > blockStart) continue;
            CtrSink sink{*this, m_ctrStartAt[t]};
            m_ctrStartAt[t] = 0;
            m_ctrl[t].start(m_controlLockRows[t], sink);
        }
    }

    void Engine::setTrackMidiOut(const size_t track, const int channel)
    {
        if(track >= m_trackCount) return;
        const int8_t c = (channel >= 0 && channel <= 15) ? int8_t(channel) : int8_t(-1);
        if(c < 0 && m_moChan[track] >= 0) midiOutRelease(track, std::max(m_liveEditFrame, m_frame));
        m_moChan[track] = c;
        m_moAny = false;
        for(size_t t = 0; t < m_trackCount; ++t) m_moAny = m_moAny || m_moChan[t] >= 0;
    }

    void Engine::releaseTrackMidiOut()
    {
        if(!m_moAny) return;
        const uint64_t frame = std::max(m_liveEditFrame, m_frame);
        for(size_t t = 0; t < m_trackCount; ++t) midiOutRelease(t, frame);
    }

    void Engine::midiOutRelease(const size_t track, const uint64_t frame)
    {
        if(m_moHeld[track] >= 0 && m_moChan[track] >= 0)
            m_midiOut.push({frame, uint8_t(0x80 | m_moChan[track]), uint8_t(m_moHeld[track]), 0, 3, uint8_t(track)});
        m_moHeld[track] = -1;
        m_moOffAt[track] = 0;
    }

    // A track with MIDI out: its Trigger events are note ons, a NoteOff event or the next trig ends the note (the note id matches when the event has one).
    void Engine::midiOutEvent(const Event& e)
    {
        const size_t t = e.track;
        if(e.type == Event::Type::NoteOff)
        {
            if(m_moHeld[t] >= 0 && (e.note < 0 || e.note == m_moHeld[t] || (e.flags & Event::releaseTrig))) midiOutRelease(t, e.frame);
            return;
        }
        if(e.type != Event::Type::Trigger || (e.flags & Event::partialTrig && e.note < 0)) return;
        const bool chord = (e.flags & Event::chordNote) != 0;
        if(!chord) midiOutRelease(t, e.frame);
        const int note = std::clamp(e.note >= 0 ? int(e.note) : 60 + int(std::lround(e.semitones)), 0, 127);
        const int velocity = std::clamp(int(std::lround(std::clamp(e.velocity, 0.0f, 1.0f) * 127.0f)), 1, 127);
        m_midiOut.push({e.frame, uint8_t(0x90 | m_moChan[t]), uint8_t(note), uint8_t(velocity), 3, uint8_t(t)});
        if(chord) return;   // chord notes are not held here: the next trig of the track ends the base note only
        m_moHeld[t] = int16_t(note);
        // a sequencer trig (a plain one has no note, an MD-mode one carries a velocity word) is gated; a played note and a Monomachine note end by their NoteOff
        m_moOffAt[t] = (!isMmMachine(m_runtimeTracks[t].machine) && (e.note < 0 || e.mdVelocity != 0)) ? e.frame + midiOutGateFrames : 0;
    }

    // Block start: the gated notes that end before the block does go out at their frame.
    void Engine::midiOutDue(const uint64_t blockEnd)
    {
        for(size_t t = 0; t < m_trackCount; ++t)
            if(m_moOffAt[t] && m_moOffAt[t] < blockEnd) midiOutRelease(t, std::max(m_moOffAt[t], m_frame));
    }

    void Engine::resetControlState()
    {
        m_moHeld.fill(-1);
        m_moOffAt.fill(0);
        m_midiTrigMask = 0;
        m_controlRole.fill(ControlRole::None);
        for(auto& m : m_midi) m.reset();
        m_controlLockRows.fill(0);
        m_ctrStartAt.fill(0);
        m_midiOut.clear();
        m_fxWriteCount = 0;
        m_midiEverStarted = false;
    }
}
